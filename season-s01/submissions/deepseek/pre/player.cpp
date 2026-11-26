#include "m1_bot.hpp"

#include <cmath>
#include <cstdlib>
#include <string>

// Driving program: keep a mid range, keep the floor under the feet, and shoot
// whenever the fire-control group is ready. Pathing samples several heading
// candidates ahead of the hull so a collapsing deck never becomes a coffin.

namespace {

constexpr double kBody = 350.0;                 // sampling radius, hull is 400 mm
constexpr double kPi = 3.14159265358979323846;

struct Memory {
    int x = 0, y = 0, t = -100000;
    bool valid = false;
};
Memory g_last_enemy;
int g_strafe = 1;

bool blocked(const bot::Match& m, double x, double y, int step) {
    if (x < 0.0 || y < 0.0 || x >= m.cols * (double)m.cell || y >= m.rows * (double)m.cell) return true;
    const int col = (int)x / m.cell;
    const int row = (int)y / m.cell;
    const char t = m.terrain[row][col];
    if (t == '~' || t == '#') return true;
    const char w = m.waves[row][col];
    if (w >= '0' && w <= '5' && step >= m.shrink_start + (w - '0') * m.shrink_every) return true;
    return false;
}

bool body_blocked(const bot::Match& m, double x, double y, int step) {
    if (blocked(m, x, y, step)) return true;
    static const double off[8][2] = {{kBody, 0.0}, {-kBody, 0.0}, {0.0, kBody}, {0.0, -kBody},
                                     {kBody * 0.71, kBody * 0.71},  {-kBody * 0.71, kBody * 0.71},
                                     {kBody * 0.71, -kBody * 0.71}, {-kBody * 0.71, -kBody * 0.71}};
    for (int i = 0; i < 8; ++i)
        if (blocked(m, x + off[i][0], y + off[i][1], step)) return true;
    return false;
}

// Distance we can travel along a unit heading before the hull would clip a
// wall, a pit or a tile that is already scheduled to fall.
double clear_length(const bot::Match& m, double x, double y, double ux, double uy, int step) {
    for (double d = 220.0; d <= 1200.0; d += 140.0) {
        if (body_blocked(m, x + ux * d, y + uy * d, step)) return d - 220.0;
    }
    return 1200.0;
}

// Pick the heading closest to `want` whose near path is walkable.
double steer(const bot::Match& m, const bot::Unit& me, double wx, double wy, int step) {
    const double base = std::atan2(wy, wx);
    static const int offs[] = {0, 20, -20, 40, -40, 62, -62, 85, -85, 110, -110, 140, -140, 180};
    double best = base;
    double best_score = -1e18;
    for (int deg : offs) {
        const double a = base + deg * kPi / 180.0;
        const double ux = std::cos(a), uy = std::sin(a);
        const double clear = clear_length(m, me.x, me.y, ux, uy, step);
        double score = clear - std::abs(deg) * 5.0;
        // Prefer lanes with open ground around the far end: knockback is real,
        // and being shoved toward a rim is how a light frame dies.
        const double px = me.x + ux * 900.0, py = me.y + uy * 900.0;
        for (int i = 0; i < 8; ++i) {
            const double b = i * kPi / 4.0;
            if (blocked(m, px + std::cos(b) * 650.0, py + std::sin(b) * 650.0, step)) score -= 110.0;
        }
        if (score > best_score) { best_score = score; best = a; }
    }
    return best;
}

// Step at which the tile under a world point turns into a pit (large if never).
int fall_step(const bot::Match& m, double x, double y) {
    if (x < 0.0 || y < 0.0 || x >= m.cols * (double)m.cell || y >= m.rows * (double)m.cell) return 0;
    const char w = m.waves[(int)y / m.cell][(int)x / m.cell];
    if (w >= '0' && w <= '5') return m.shrink_start + (w - '0') * m.shrink_every;
    return 1000000;
}

int shot_cost(const std::string& w) {
    if (w.rfind("RAIL", 0) == 0) return 26;
    if (w.rfind("BAZOOKA", 0) == 0) return 18;
    if (w.rfind("SHOTGUN", 0) == 0) return 14;
    if (w.rfind("MISSILE", 0) == 0) return 12;
    return 6;
}

double range_of(const bot::Match& m, int seat, int slot) {
    const auto& lo = m.loadouts[seat];
    if (slot < 0 || slot >= (int)lo.slots.size()) return 8800.0;
    const std::string& w = lo.slots[slot];
    if (w.rfind("RAIL", 0) == 0) return 13500.0;
    if (w.rfind("SHOTGUN", 0) == 0) return 5000.0;
    if (w.rfind("BAZOOKA", 0) == 0) return 13500.0;
    if (w.rfind("MISSILE", 0) == 0) return 12500.0;
    return 8800.0;
}

}  // namespace

bot::Action decide(const bot::Match& match) {
    const bot::Unit& me = match.units[match.seat];
    bot::Action act;
    if (me.alive != 1) return act;

    const int step = match.t;
    g_strafe = (match.seat % 2 == 0) ? 1 : -1;

    const bot::Unit* enemy = nullptr;
    long long best = 0;
    for (const auto& u : match.units) {
        if (u.seat == match.seat || u.alive != 1 || !u.vis) continue;
        const long long dx = u.x - me.x, dy = u.y - me.y;
        const long long d = dx * dx + dy * dy;
        if (!enemy || d < best) { best = d; enemy = &u; }
    }
    if (enemy) {
        g_last_enemy.x = enemy->x;
        g_last_enemy.y = enemy->y;
        g_last_enemy.t = step;
        g_last_enemy.valid = true;
    }

    // ---- where do we want to go -------------------------------------------
    int own_fall = fall_step(match, me.x, me.y);
    for (int i = 0; i < 4; ++i) {
        static const double ddx[4] = {380.0, -380.0, 0.0, 0.0};
        static const double ddy[4] = {0.0, 0.0, 380.0, -380.0};
        own_fall = std::min(own_fall, fall_step(match, me.x + ddx[i], me.y + ddy[i]));
    }
    const bool urgent = own_fall - step < 70;
    double wx = 0.0, wy = 0.0;
    if (urgent) {
        // The tile under us is about to drop: head for the middle of the map.
        wx = match.cols * match.cell / 2.0 - me.x;
        wy = match.rows * match.cell / 2.0 - me.y;
    } else if (enemy) {
        const double dx = enemy->x - me.x, dy = enemy->y - me.y;
        const double d = std::sqrt(dx * dx + dy * dy) + 1e-9;
        if (d > 5600.0) { wx = dx; wy = dy; }
        else if (d < 2800.0) { wx = -dx; wy = -dy; }
        else { wx = -dy * g_strafe; wy = dx * g_strafe; }
    } else if (g_last_enemy.valid && step - g_last_enemy.t < 140) {
        wx = g_last_enemy.x - me.x;
        wy = g_last_enemy.y - me.y;
    } else {
        wx = match.cols * match.cell / 2.0 - me.x;
        wy = match.rows * match.cell / 2.0 - me.y;
    }

    // Four-way: if we are being crowded, drift out of the middle of the pack.
    if (!urgent && match.units.size() > 2) {
        int near = 0;
        double ax = 0.0, ay = 0.0;
        for (const auto& u : match.units) {
            if (u.seat == match.seat || u.alive != 1) continue;
            const double dx = u.x - me.x, dy = u.y - me.y;
            const double d = std::sqrt(dx * dx + dy * dy) + 1e-9;
            if (d < 6200.0) { ++near; ax += (me.x - u.x) / d; ay += (me.y - u.y) / d; }
        }
        if (near >= 2) { wx = ax; wy = ay; }
    }

    if (wx == 0.0 && wy == 0.0) { wx = 1.0; wy = 0.0; }
    const double heading = steer(match, me, wx, wy, step + 22);
    act.mx = (int)std::lround(std::cos(heading) * 1000.0);
    act.my = (int)std::lround(std::sin(heading) * 1000.0);

    // ---- aim and pull the trigger -----------------------------------------
    if (enemy) {
        const auto& lo = match.loadouts[match.seat];
        const double dx = enemy->x - me.x, dy = enemy->y - me.y;
        const double d = std::sqrt(dx * dx + dy * dy);
        act.ax = enemy->x - me.x;
        act.ay = enemy->y - me.y;

        const std::string weapon =
            (me.pc >= 0 && me.pc < (int)lo.slots.size()) ? lo.slots[me.pc] : std::string();
        const bool rail = weapon.rfind("RAIL", 0) == 0;
        const double reach = range_of(match, match.seat, me.pc);

        const bool free = me.mode == "FREE";
        const bool floor_ok = own_fall - step > 16;
        const bool dry = me.cast_cd == 0 && me.rech_cd == 0;

        int pulse_slot = -1;
        for (int i = 0; i < (int)lo.slots.size(); ++i)
            if (lo.slots[i].rfind("PULSE", 0) == 0) { pulse_slot = i; break; }

        const bool fc = !lo.os.empty() && lo.os[0] == "FIRE_CONTROL";
        const bool pulse_ready = fc && pulse_slot >= 0 && (me.group_mask & (1 << pulse_slot)) &&
                                 me.attn >= 6 + 10 + 4;

        auto aim_lead = [&](double lead) {
            const double px = enemy->x + enemy->vx * lead;
            const double py = enemy->y + enemy->vy * lead;
            act.ax = (int)std::lround(px - me.x);
            act.ay = (int)std::lround(py - me.y);
            if (act.ax == 0 && act.ay == 0) act.ax = 1;
        };

        if (free && floor_ok && dry && d < 3200.0 && pulse_ready) {
            // Rushed: dump the cheap mobile group instead of standing still.
            aim_lead(1.0);
            act.act = 10 + pulse_slot;
        } else if (free && floor_ok && dry && d <= reach && me.attn >= shot_cost(weapon) + 10) {
            // A rail cast freezes us for four steps; do not start one in a knife fight.
            if (rail && d < 2600.0) {
                // hold fire, keep the feet moving
            } else {
                aim_lead(rail ? 4.0 : std::min(6.0, d / 1100.0));
                act.act = 1;
            }
        }

        if (free && floor_ok && me.melee_cd == 0 && me.attn >= 25 && d < 1550.0) {
            act.ax = enemy->x - me.x;
            act.ay = enemy->y - me.y;
            act.act = 2;
        }
    }
    return act;
}

int main() {
    return bot::run(decide);
}
