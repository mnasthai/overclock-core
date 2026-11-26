#include "m1_bot.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

// 豆包选手 · 下半场驾驶员
// 上半场复盘：轻机 160 甲在重炮/激光面前主要以 HP_KO 出局（单挑 137 次 HP_KO、
// 混战 493 次），且无脑急推贴近等于主动撞进即时激光。
// 下半场：重机架扛冲击，中距离保持 4～8.5 m 火力带，重炮高冲击组制造失衡、
// 激光即时穿盾、导弹追踪；横向走位防直线火力，急推只用于躲弹和拉开距离。

namespace {

using bot::Action;
using bot::Match;
using bot::Unit;

constexpr int kCell = 500;
constexpr int kRadius = 400;
constexpr double kPi = 3.14159265358979323846;

constexpr long long kRangeClose = 4000;   // 小于该距离开始后撤
constexpr long long kRangeFar = 8500;     // 大于该距离开始靠近
constexpr long long kWeaponRange = 14000;

struct EnemyMem {
    bool has = false;
    bool alive = true;
    int x = 0, y = 0, vx = 0, vy = 0;
    int ap = 0;
    int seen = -1;
    int stagger = 0;
};

std::array<EnemyMem, 4> g_mem;

double g_last_ang = 0.0;
bool g_has_last = false;

inline long long lensq(int dx, int dy) {
    return 1LL * dx * dx + 1LL * dy * dy;
}

bool standable(const Match& m, int c, int r) {
    if (c < 0 || r < 0 || c >= m.cols || r >= m.rows) return false;
    const char t = m.terrain[r][c];
    if (t == '~' || t == '#') return false;
    const char w = m.waves[r][c];
    if (w != '.') {
        const int wv = w - '0';
        if (wv <= m.wave) return false;
    }
    return true;
}

inline int floor_div(int a, int b) {
    return a >= 0 ? a / b : (a - b + 1) / b;
}

bool pos_safe(const Match& m, int x, int y) {
    int c0 = floor_div(x - kRadius, kCell);
    int c1 = floor_div(x + kRadius, kCell);
    int r0 = floor_div(y - kRadius, kCell);
    int r1 = floor_div(y + kRadius, kCell);
    for (int r = r0; r <= r1; ++r) {
        for (int c = c0; c <= c1; ++c) {
            if (!standable(m, c, r)) return false;
        }
    }
    return true;
}

// 急推单段约 1100mm，实际落点与 550mm 中途点都要当前可站立。
bool qb_landing_safe(const Match& m, int sx, int sy, int dirx, int diry) {
    const double l = std::sqrt(double(lensq(dirx, diry)));
    if (l < 1.0) return false;
    const int jx = int(1100.0 * dirx / l);
    const int jy = int(1100.0 * diry / l);
    return pos_safe(m, sx + jx / 2, sy + jy / 2) &&
           pos_safe(m, sx + jx, sy + jy);
}

bool choose_move(const Match& m, int sx, int sy, int gx, int gy, int& ox, int& oy,
                 bool keep_heading = true) {
    int dx = gx - sx, dy = gy - sy;
    if (dx == 0 && dy == 0) {
        ox = 0;
        oy = 0;
        return true;
    }
    const double base = std::atan2(double(dy), double(dx));
    const double offsets[] = {0.0, 0.7854, -0.7854, 1.5708, -1.5708, 2.3562, -2.3562, kPi};
    bool found = false;
    double best_ang = 0.0;
    double best_diff = 1e9;
    for (double off : offsets) {
        const double ang = base + off;
        const int vx = int(900.0 * std::cos(ang));
        const int vy = int(900.0 * std::sin(ang));
        if (!pos_safe(m, sx + vx, sy + vy) ||
            !pos_safe(m, sx + vx / 2, sy + vy / 2)) {
            continue;
        }
        double diff;
        if (keep_heading && g_has_last) {
            diff = std::fabs(ang - g_last_ang);
            diff = std::fmod(diff, 2.0 * kPi);
            if (diff > kPi) diff = 2.0 * kPi - diff;
        } else {
            diff = std::fabs(off);
        }
        if (diff < best_diff) {
            best_diff = diff;
            best_ang = ang;
            found = true;
        }
    }
    if (found) {
        g_last_ang = best_ang;
        g_has_last = true;
        ox = int(900.0 * std::cos(best_ang));
        oy = int(900.0 * std::sin(best_ang));
        return true;
    }
    if (!pos_safe(m, sx, sy)) {
        ox = dx;
        oy = dy;
        return true;
    }
    return false;
}

bool nearest_perm_safe(const Match& m, int x, int y, int& gx, int& gy) {
    long long best = std::numeric_limits<long long>::max();
    bool found = false;
    for (int r = 0; r < m.rows; ++r) {
        for (int c = 0; c < m.cols; ++c) {
            if (m.waves[r][c] != '.') continue;
            const char t = m.terrain[r][c];
            if (t == '~' || t == '#') continue;
            const int px = c * kCell + kCell / 2;
            const int py = r * kCell + kCell / 2;
            const long long d = lensq(px - x, py - y);
            if (d < best) {
                best = d;
                gx = px;
                gy = py;
                found = true;
            }
        }
    }
    return found;
}

void extrapolate(const Match& m, const EnemyMem& e, int& x, int& y) {
    int age = std::max(0, std::min(m.t - e.seen, 6));
    x = e.x + std::max(-450 * age, std::min(e.vx * age, 450 * age));
    y = e.y + std::max(-450 * age, std::min(e.vy * age, 450 * age));
}

struct Threat {
    bool exists = false;
    double tca = 1e9;
    int vx = 0, vy = 0;
};

Threat assess_threat(const Match& m, const Unit& me) {
    Threat th;
    for (const auto& e : m.entities) {
        if (e.owner == m.seat) continue;
        const int age = std::max(0, std::min(e.age, 6));
        const int ex = e.x + e.vx * age;
        const int ey = e.y + e.vy * age;
        const long long sp2 = lensq(e.vx, e.vy);
        double tca = 1e9;
        if (sp2 == 0) {
            const double d = std::sqrt(double(lensq(ex - me.x, ey - me.y)));
            if (d <= 400.0 + e.r + 300.0) tca = 0.0;
        } else {
            const double rx = double(me.x - ex);
            const double ry = double(me.y - ey);
            const double t = (rx * e.vx + ry * e.vy) / double(sp2);
            if (t < 0.0 || t > 12.0) continue;
            const double close_x = ex + e.vx * t - me.x;
            const double close_y = ey + e.vy * t - me.y;
            const double mind = std::sqrt(close_x * close_x + close_y * close_y);
            if (mind <= 400.0 + e.r + 250.0) tca = t;
        }
        if (tca < th.tca) {
            th.tca = tca;
            th.vx = e.vx;
            th.vy = e.vy;
            th.exists = true;
        }
    }
    return th;
}

bool dodge_dir(const Match& m, const Unit& me, const Threat& th, int& ax, int& ay) {
    const double vlen = std::sqrt(double(lensq(th.vx, th.vy)));
    if (vlen < 1.0) return false;
    const double ux = th.vx / vlen, uy = th.vy / vlen;
    const double px = -uy, py = ux;
    const int candidates[][2] = {
        {int(1000 * px), int(1000 * py)},
        {int(-1000 * px), int(-1000 * py)},
    };
    for (auto& cand : candidates) {
        if (qb_landing_safe(m, me.x, me.y, cand[0], cand[1])) {
            ax = cand[0];
            ay = cand[1];
            return true;
        }
    }
    return false;
}

// 当前 pc 组起始载荷的射程与注意力需求。
void weapon_spec(const std::string& w, long long& range, int& attn_need, double& bullet_speed) {
    range = kWeaponRange;
    attn_need = 22;
    bullet_speed = 1200.0;
    if (w == "BAZOOKA") {
        range = 14000;
        attn_need = 38;   // 28 组费 + 10 底线
        bullet_speed = 800.0;  // HIGH_IMPACT 弹速 ×0.75，较慢
    } else if (w == "RAIL_BEAM") {
        range = 14000;
        attn_need = 36;   // 26 + 10
        bullet_speed = 0.0;   // 即时射线，无提前量
    } else if (w == "MISSILE") {
        range = 13000;
        attn_need = 22;
        bullet_speed = 1000.0;
    } else if (w == "SHOTGUN_PELLET") {
        range = 5000;
        attn_need = 24;
        bullet_speed = 1100.0;
    } else if (w == "PULSE_RIFLE") {
        range = 9000;
        attn_need = 16;
        bullet_speed = 1200.0;
    }
}

}  // namespace

bot::Action decide(const bot::Match& m) {
    const Unit& me = m.units[m.seat];
    if (me.alive != 1) return {};

    const bool free = (me.mode == "FREE");

    // 1) 更新敌人记忆。
    for (const auto& u : m.units) {
        if (u.seat == m.seat) continue;
        auto& em = g_mem[u.seat];
        if (u.alive == 0) {
            em.alive = false;
            continue;
        }
        if (u.alive == 1 && u.vis == 1) {
            em.has = true;
            em.alive = true;
            em.x = u.x;
            em.y = u.y;
            em.vx = u.vx;
            em.vy = u.vy;
            em.ap = u.ap;
            em.seen = u.seen_t;
            em.stagger = u.stagger_t;
        }
    }

    // 2) 选目标，失衡优先。
    int target = -1;
    long long best_d = std::numeric_limits<long long>::max();
    for (const auto& u : m.units) {
        if (u.seat == m.seat) continue;
        const auto& em = g_mem[u.seat];
        if (!em.has || !em.alive || m.t - em.seen > 200) continue;
        int ex, ey;
        extrapolate(m, em, ex, ey);
        long long score = lensq(ex - me.x, ey - me.y);
        if (em.stagger > 0) score -= 3000 * 3000LL;
        if (score < best_d) {
            best_d = score;
            target = u.seat;
        }
    }

    int tx = 0, ty = 0;
    bool have_target = false;
    if (target >= 0) {
        extrapolate(m, g_mem[target], tx, ty);
        have_target = true;
    }

    const long long d2 = have_target ? lensq(tx - me.x, ty - me.y) : 0;

    // 3) 来袭弹丸，紧迫时急推躲或举盾。
    const Threat th = assess_threat(m, me);
    if (free && th.exists && th.tca <= 3.0) {
        if (me.qb_cd == 0 && me.attn >= 18) {
            int ax, ay;
            if (dodge_dir(m, me, th, ax, ay)) {
                return {0, 0, 3, ax, ay};
            }
        }
        if (me.guard_cd == 0 && me.attn >= 20) {
            return {0, 0, 4, (me.x - th.vx) - me.x, (me.y - th.vy) - me.y};
        }
    }

    // 4) 走位目标。缩圈临近（提前 100 步/5 秒）或已开始，就主动撤向一个
    // 锁定的永久安全格，靠提前移动而不是保守预判来避免被塌陷困住。
    int gx, gy;
    bool safe_goal = nearest_perm_safe(m, me.x, me.y, gx, gy);
    const bool retreat_phase = (m.t >= m.shrink_start - 100);
    const int my_c = me.x / kCell, my_r = me.y / kCell;
    const bool on_perm = (my_c >= 0 && my_r >= 0 && my_c < m.cols && my_r < m.rows &&
                         m.waves[my_r][my_c] == '.');

    // 锁定的集结点；m.t==0 时重置，保证同一进程跑多局也不串。
    static int s_rally_x = -1, s_rally_y = -1;
    if (m.t == 0) {
        s_rally_x = -1;
        s_rally_y = -1;
    }
    if (retreat_phase && s_rally_x < 0) {
        nearest_perm_safe(m, me.x, me.y, s_rally_x, s_rally_y);
    }

    bool keep_heading = true;
    if (retreat_phase) {
        gx = s_rally_x;
        gy = s_rally_y;
        keep_heading = false;  // 直接朝锁定点，不被历史方向带偏绕大圈
        // 已在永久安全格、且敌人也在永久安全区时，留在安全区内继续接敌。
        if (have_target && on_perm) {
            const int ec = tx / kCell, er = ty / kCell;
            if (ec >= 0 && er >= 0 && ec < m.cols && er < m.rows &&
                m.waves[er][ec] == '.') {
                gx = tx;
                gy = ty;
                keep_heading = true;
            }
        }
    } else if (have_target) {
        const double d = std::sqrt(double(d2));
        if (d > double(kRangeFar)) {
            gx = tx;  // 靠近
            gy = ty;
        } else if (d < double(kRangeClose)) {
            gx = me.x - (tx - me.x);  // 后撤拉开
            gy = me.y - (ty - me.y);
        } else {
            // 火力带内横向移动，规避直线/即时火力。
            const int dx = tx - me.x, dy = ty - me.y;
            const double l = std::sqrt(double(lensq(dx, dy)));
            if (l > 1.0) {
                gx = me.x + int(5000.0 * -dy / l);
                gy = me.y + int(5000.0 * dx / l);
            } else {
                gx = tx;
                gy = ty;
            }
        }
    } else if (!safe_goal) {
        gx = m.cols * kCell / 2;
        gy = m.rows * kCell / 2;
    }

    int mx = 0, my = 0;
    choose_move(m, me.x, me.y, gx, gy, mx, my, keep_heading);

    // 5) 瞄准：激光即时无提前量，其余按弹速加提前量。
    int ax = 0, ay = 0;
    if (have_target) {
        const auto& slots = m.loadouts[m.seat].slots;
        const std::string w = (me.pc >= 0 && me.pc < int(slots.size())) ? slots[me.pc] : "";
        long long range;
        int attn_need;
        double bspeed;
        weapon_spec(w, range, attn_need, bspeed);
        const auto& em = g_mem[target];
        int aim_x = tx, aim_y = ty;
        if (bspeed > 0.0) {
            const double lead = std::sqrt(double(d2)) / bspeed;
            aim_x = tx + int(em.vx * lead);
            aim_y = ty + int(em.vy * lead);
        }
        ax = aim_x - me.x;
        ay = aim_y - me.y;
        if (ax == 0 && ay == 0) ax = 1;
    }

    if (!free) {
        return {mx, my, 0, ax, ay};
    }

    if (have_target) {
        const auto& slots = m.loadouts[m.seat].slots;
        const std::string w = (me.pc >= 0 && me.pc < int(slots.size())) ? slots[me.pc] : "";
        long long range;
        int attn_need;
        double bspeed;
        weapon_spec(w, range, attn_need, bspeed);
        const auto& em = g_mem[target];

        // 6a) 敌人失衡且贴脸才近战，重机不主动追刀。
        if (em.stagger > 0 && d2 <= 2200LL * 2200LL &&
            me.melee_cd == 0 && me.attn >= 25) {
            return {mx, my, 2, tx - me.x, ty - me.y};
        }

        // 6b) 敌人贴脸且急推可用，反向急推拉开距离。
        if (d2 < 3500LL * 3500LL && me.qb_cd == 0 && me.attn >= 18 &&
            qb_landing_safe(m, me.x, me.y, me.x - tx, me.y - ty)) {
            return {0, 0, 3, me.x - tx, me.y - ty};
        }

        // 6c) 射程内、冷却与注意力满足，顺序开火。
        if (me.cast_cd == 0 && me.rech_cd == 0 &&
            d2 <= range * range && me.attn >= attn_need) {
            return {mx, my, 1, ax, ay};
        }
    }

    return {mx, my, 0, ax, ay};
}

int main() {
    return bot::run(decide);
}
