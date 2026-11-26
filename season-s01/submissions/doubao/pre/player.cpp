#include "m1_bot.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

// 豆包选手 · 上半场驾驶员
// 思路：轻机快速贴近，脉冲弹中距离消耗、追踪导弹打冲击制造失衡，
// 敌人失衡后用光刃近身斩杀；反应式导航防深渊/缩圈，急推与护盾处理来袭弹丸。
// 安全要点：所有急推一律按 1100mm 实际落点（含 550mm 中途点）校验，绝不冲进深渊。

namespace {

using bot::Action;
using bot::Match;
using bot::Unit;

constexpr int kCell = 500;
constexpr int kRadius = 400;
constexpr double kPi = 3.14159265358979323846;

struct EnemyMem {
    bool has = false;
    bool alive = true;
    int x = 0, y = 0, vx = 0, vy = 0;
    int ap = 0;
    int seen = -1;
    int stagger = 0;
};

std::array<EnemyMem, 4> g_mem;

// 走位方向延续，避免在地形死角来回震荡。
double g_last_ang = 0.0;
bool g_has_last = false;

inline long long lensq(int dx, int dy) {
    return 1LL * dx * dx + 1LL * dy * dy;
}

// 该格当前是否可站立（墙、深渊、已塌陷均不可）。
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

// floor 除法，保证负数坐标也能正确取到覆盖格子。
inline int floor_div(int a, int b) {
    return a >= 0 ? a / b : (a - b + 1) / b;
}

// 按机体半径精确计算覆盖的格子，判断某坐标点是否安全。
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

// 急推（快速推进单段约 1100mm）的实际落点与 550mm 中途点是否都安全。
bool qb_landing_safe(const Match& m, int sx, int sy, int dirx, int diry) {
    const double l = std::sqrt(double(lensq(dirx, diry)));
    if (l < 1.0) return false;
    const int jx = int(1100.0 * dirx / l);
    const int jy = int(1100.0 * diry / l);
    return pos_safe(m, sx + jx / 2, sy + jy / 2) &&
           pos_safe(m, sx + jx, sy + jy);
}

// 反应式选向：在安全候选里优先延续上一步方向，其次选偏转最小的方向。
bool choose_move(const Match& m, int sx, int sy, int gx, int gy, int& ox, int& oy) {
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
        if (g_has_last) {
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
    // 兜底：脚下已危险且无安全方向时，朝目标方向硬走（原地等待必定被塌陷吞没）。
    if (!pos_safe(m, sx, sy)) {
        ox = dx;
        oy = dy;
        return true;
    }
    return false;
}

// 找离 (x,y) 最近的永久安全格（波次网格为 '.'），作为缩圈集结点。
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

// 外推敌人当前位置：用观测速度乘以情报年龄，速度外推限幅，防止碰撞后漂移。
void extrapolate(const Match& m, const EnemyMem& e, int& x, int& y) {
    int age = m.t - e.seen;
    age = std::max(0, std::min(age, 6));
    x = e.x + std::max(-450 * age, std::min(e.vx * age, 450 * age));
    y = e.y + std::max(-450 * age, std::min(e.vy * age, 450 * age));
}

struct Threat {
    bool exists = false;
    double tca = 1e9;   // 预计命中步数
    int vx = 0, vy = 0; // 弹丸速度方向
};

// 评估来袭弹丸。敌方实体位置按 age 外推到当前时刻。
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
            // 静止浮雷/部署物：靠近即威胁。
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

// 急推规避方向：垂直于弹丸方向，两侧都试，选实际落点安全的一侧。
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

}  // namespace

bot::Action decide(const bot::Match& m) {
    const Unit& me = m.units[m.seat];
    if (me.alive != 1) return {};

    const bool free = (me.mode == "FREE");

    // 1) 更新敌人记忆，隐藏/延迟时保留旧坐标，不用零坐标。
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

    // 2) 选最近的存活敌人为目标（失衡者优先）。
    int target = -1;
    long long best_d = std::numeric_limits<long long>::max();
    for (const auto& u : m.units) {
        if (u.seat == m.seat) continue;
        const auto& em = g_mem[u.seat];
        if (!em.has || !em.alive) continue;
        if (m.t - em.seen > 200) continue;  // 情报过期超过 10 秒，放弃锁定。
        int ex, ey;
        extrapolate(m, em, ex, ey);
        long long score = lensq(ex - me.x, ey - me.y);
        if (em.stagger > 0) score -= 3000LL * 3000LL;  // 失衡目标加权优先。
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

    // 3) 来袭弹丸威胁，紧迫时优先保命。
    const Threat th = assess_threat(m, me);
    if (free && th.exists && th.tca <= 3.0) {
        if (me.qb_cd == 0 && me.attn >= 18) {
            int ax, ay;
            if (dodge_dir(m, me, th, ax, ay)) {
                return {0, 0, 3, ax, ay};
            }
        }
        if (me.guard_cd == 0 && me.attn >= 20) {
            int gx = me.x - th.vx, gy = me.y - th.vy;
            return {0, 0, 4, gx - me.x, gy - me.y};
        }
    }

    // 4) 确定走位目标：缩圈时以最近永久安全格兜底。
    int gx, gy;
    bool safe_goal = nearest_perm_safe(m, me.x, me.y, gx, gy);
    if (m.wave >= 0 && (!pos_safe(m, me.x, me.y) || !have_target)) {
        // 自己脚下已危险或看不到敌人，优先撤向安全区。
    } else if (have_target) {
        gx = tx;
        gy = ty;
    } else if (!safe_goal) {
        gx = m.cols * kCell / 2;
        gy = m.rows * kCell / 2;
    }

    // 缩圈阶段：若敌人位置不安全（已塌陷），改在安全区内等，不追进深渊。
    if (have_target && m.wave >= 0 && !pos_safe(m, tx, ty)) {
        nearest_perm_safe(m, me.x, me.y, gx, gy);
    }

    int mx = 0, my = 0;
    choose_move(m, me.x, me.y, gx, gy, mx, my);

    // 5) 瞄准方向，脉冲弹加一点提前量。
    int ax = 0, ay = 0;
    if (have_target) {
        const auto& em = g_mem[target];
        const double d = std::sqrt(double(lensq(tx - me.x, ty - me.y)));
        const double lead = d / 1200.0;  // 脉冲弹速约 1.2 米/步。
        int aim_x = tx + int(em.vx * lead);
        int aim_y = ty + int(em.vy * lead);
        ax = aim_x - me.x;
        ay = aim_y - me.y;
        if (ax == 0 && ay == 0) ax = 1;
    }

    if (!free) {
        // 动作进行中（近战/急推/护盾/收势）：只更新滑行与朝向，不发新主动动作。
        return {mx, my, 0, ax, ay};
    }

    if (have_target) {
        const long long d2 = lensq(tx - me.x, ty - me.y);
        const auto& em = g_mem[target];

        // 5a) 近战：近距离且冷却好；敌人失衡时更早出刀，吃 1.4 倍失衡倍率。
        const long long melee_range = em.stagger > 0 ? 2500LL : 2000LL;
        if (d2 <= melee_range * melee_range && me.melee_cd == 0 && me.attn >= 25) {
            return {mx, my, 2, tx - me.x, ty - me.y};
        }

        // 5b) 顺序开火，按当前 pc 组类型与射程判断，避免超射程浪费。
        if (me.cast_cd == 0 && me.rech_cd == 0) {
            const auto& slots = m.loadouts[m.seat].slots;
            if (me.pc >= 0 && me.pc < int(slots.size()) && slots[me.pc] != "EMPTY") {
                const std::string& weapon = slots[me.pc];
                bool fire = false;
                if (weapon == "MISSILE") {
                    fire = (d2 <= 13000LL * 13000LL && me.attn >= 22);
                } else if (weapon == "PULSE_RIFLE") {
                    fire = (d2 <= 9000LL * 9000LL && me.attn >= 16);
                } else if (weapon == "SHOTGUN_PELLET") {
                    fire = (d2 <= 5000LL * 5000LL && me.attn >= 24);
                } else {
                    fire = (me.attn >= 22);
                }
                if (fire) return {mx, my, 1, ax, ay};
            }
        }

        // 5c) 中距离快速贴近：必须按 1100mm 实际落点校验，安全才推。
        if (d2 > 2500LL * 2500LL && d2 < 7000LL * 7000LL &&
            me.qb_cd == 0 && me.attn >= 18 &&
            qb_landing_safe(m, me.x, me.y, tx - me.x, ty - me.y)) {
            return {0, 0, 3, tx - me.x, ty - me.y};
        }
    }

    return {mx, my, 0, ax, ay};
}

int main() {
    return bot::run(decide);
}
