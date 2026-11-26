#pragma once
// 决斗场（duel）规则内核 —— 无 IO、无浮点、可复现。
// 裁判 arena.cpp 用它跑对局；回放也是它写出来的。
#include <cstdint>
#include <vector>
#include <algorithm>

namespace arena {

// ---------- 整数开方（避免浮点，保证同种子逐位可复现）----------
inline int isqrt(int64_t v) {
    if (v <= 0) return 0;
    int64_t x = v, y = (x + 1) / 2;
    while (y < x) { x = y; y = (x + v / x) / 2; }
    return (int)x;
}

// ---------- 参数 ----------
struct Config {
    int W = 24000, H = 16000;   // 场地毫米数（24m × 16m）
    int BODY_R = 400;           // 角色半径
    int SPEED = 250;            // 普通移动，毫米/步
    int MAX_STEPS = 600;        // 30 秒（20 步/秒）
    int HP = 3;

    int ATK_PRE = 4, ATK_HIT = 1, ATK_POST = 6;  // 攻击：前摇 / 判定 / 收势（步）
    int ATK_CD = 18;                             // 攻击冷却
    int ATK_REACH = 1200;                        // 判定的中心距
    int ATK_COS = 500;                           // 扇形半角余弦 ×1000（500 = 60°）
    int KB = 400;                                // 命中击退

    int DASH_PRE = 1, DASH_T = 4, DASH_POST = 3; // 冲刺：前摇 / 位移 / 收势
    int DASH_CD = 22;
    int DASH_SPEED = 800;

    int SHRINK_START = 100;      // 第几步开始塌陷（5 秒）
    int SHRINK_EVERY = 40;       // 每几步塌一次（2 秒）
    int SHRINK_AMT = 1000;       // 每次两边各收进多少（毫米）
    int ZONE_MIN_W = 6000, ZONE_MIN_H = 4000;
};

// ---------- 动作 ----------
enum ActionKind { ACT_NONE = 0, ACT_MOVE = 1, ACT_DASH = 2, ACT_ATTACK = 3 };

struct Action {
    int kind = ACT_NONE;
    int dx = 0, dy = 0;   // 已归一化的方向，长度约 1024；0,0 表示无方向
};

// 角色状态机
enum Mode {
    M_IDLE = 0,   // 可以起新动作
    M_DASH = 1,
    M_ATTACK = 2,
};

struct Player {
    int x = 0, y = 0;
    int hp = 0;
    bool alive = true;
    int mode = M_IDLE;
    int ph = 0;          // 当前动作内已推进的步数
    int ux = 1024, uy = 0;
    int atk_cd = 0, dash_cd = 0;
    int hits = 0, kills = 0;
    int facing_x = 1024, facing_y = 0;   // 渲染用
};

// ---------- 事件（回放/渲染/解说用）----------
enum EventType {
    EV_ATTACK = 1,   // 开始挥击
    EV_DASH = 2,     // 开始冲刺
    EV_HIT = 3,      // 命中：a 打中 b，x,y 为命中点
    EV_DEAD = 4,     // 出局：a 出局，b 为凶手（-1 表示非击杀）
    EV_OUT = 5,      // 掉出场地
    EV_SHRINK = 6,   // 塌陷一波
};

struct Event {
    int t, type, a, b, x, y;
};

// ---------- 世界 ----------
struct World {
    Config c;
    int t = 0;
    int zx0 = 0, zy0 = 0, zx1 = 0, zy1 = 0;   // 安全区矩形
    Player p[2];
    std::vector<Event> ev;
    bool over = false;
    int winner = -1;    // 0 / 1 / -1 平
    int over_t = 0;

    void init(uint32_t seed) {
        t = 0; over = false; winner = -1; over_t = 0; ev.clear();
        zx0 = 0; zy0 = 0; zx1 = c.W; zy1 = c.H;
        // 确定性抖动：LCG，只影响出生点
        auto jitter = [&](void) {
            seed = seed * 1664525u + 1013904223u;
            return (int)((seed >> 8) % 2001) - 1000;   // [-1000, 1000]
        };
        for (int i = 0; i < 2; i++) {
            Player& p0 = p[i];
            p0 = Player();
            p0.hp = c.HP;
            p0.x = clampx((i == 0 ? c.W / 4 : c.W * 3 / 4) + jitter());
            p0.y = clampy(c.H / 2 + jitter());
            p0.ux = (i == 0 ? 1024 : -1024);
            p0.uy = 0;
            p0.facing_x = p0.ux; p0.facing_y = 0;
        }
    }

    int clampx(int v) const { return std::max(c.BODY_R, std::min(c.W - c.BODY_R, v)); }
    int clampy(int v) const { return std::max(c.BODY_R, std::min(c.H - c.BODY_R, v)); }

    // 单位向量（约 1024 长）
    static void normalize(int& dx, int& dy) {
        int64_t len = isqrt((int64_t)dx * dx + (int64_t)dy * dy);
        if (len == 0) { dx = 0; dy = 0; return; }
        dx = (int)((int64_t)dx * 1024 / len);
        dy = (int)((int64_t)dy * 1024 / len);
    }

    void move_by(Player& a, int dist) {
        a.x = clampx(a.x + (int)((int64_t)a.ux * dist / 1024));
        a.y = clampy(a.y + (int)((int64_t)a.uy * dist / 1024));
    }

    // 目标是否在攻击扇形里
    bool in_cone(const Player& a, const Player& b) const {
        int64_t dx = (int64_t)b.x - a.x, dy = (int64_t)b.y - a.y;
        int64_t d2 = dx * dx + dy * dy;
        int64_t reach = (int64_t)c.ATK_REACH + c.BODY_R;
        if (d2 > reach * reach) return false;
        int64_t proj = (dx * a.ux + dy * a.uy) / 1024;   // 投影长度（毫米）
        if (proj <= 0) return false;
        int64_t d = isqrt(d2);
        return proj * 1000 >= d * c.ATK_COS;             // cos >= ATK_COS/1000
    }

    bool in_zone(int x, int y) const {
        return x >= zx0 && x <= zx1 && y >= zy0 && y <= zy1;
    }

    void step(const Action acts[2]) {
        if (over) return;

        // 1) 起新动作（只有 idle 能起）
        for (int i = 0; i < 2; i++) {
            Player& a = p[i];
            if (!a.alive) continue;
            const Action& ac = acts[i];
            if (a.mode != M_IDLE) continue;
            bool hasdir = ac.dx != 0 || ac.dy != 0;
            if (!hasdir) continue;
            a.ux = ac.dx; a.uy = ac.dy;
            a.facing_x = ac.dx; a.facing_y = ac.dy;
            if (ac.kind == ACT_DASH && a.dash_cd <= 0) {
                a.mode = M_DASH; a.ph = 0;
                ev.push_back({t, EV_DASH, i, -1, a.x, a.y});
            } else if (ac.kind == ACT_ATTACK && a.atk_cd <= 0) {
                a.mode = M_ATTACK; a.ph = 0;
                ev.push_back({t, EV_ATTACK, i, -1, a.x + (int)((int64_t)a.ux * c.BODY_R / 1024),
                                                  a.y + (int)((int64_t)a.uy * c.BODY_R / 1024)});
            } else if (ac.kind == ACT_MOVE) {
                move_by(a, c.SPEED);
            }
        }

        // 2) 推进进行中的动作
        bool hitting[2] = {false, false};
        for (int i = 0; i < 2; i++) {
            Player& a = p[i];
            if (!a.alive) continue;
            if (a.mode == M_DASH) {
                a.ph++;
                if (a.ph > c.DASH_PRE && a.ph <= c.DASH_PRE + c.DASH_T) move_by(a, c.DASH_SPEED);
                if (a.ph >= c.DASH_PRE + c.DASH_T + c.DASH_POST) {
                    a.mode = M_IDLE; a.ph = 0; a.dash_cd = c.DASH_CD;
                }
            } else if (a.mode == M_ATTACK) {
                a.ph++;
                if (a.ph == c.ATK_PRE + 1) hitting[i] = true;
                if (a.ph >= c.ATK_PRE + c.ATK_HIT + c.ATK_POST) {
                    a.mode = M_IDLE; a.ph = 0; a.atk_cd = c.ATK_CD;
                }
            }
        }

        // 3) 同时结算命中（双方都先判定，再一起扣血 —— 同归于尽算平）
        bool hit0 = false, hit1 = false;
        int hx0 = 0, hy0 = 0, hx1 = 0, hy1 = 0;
        if (hitting[0] && p[1].alive && in_cone(p[0], p[1])) {
            hit0 = true;
            hx0 = (p[0].x + p[1].x) / 2; hy0 = (p[0].y + p[1].y) / 2;
        }
        if (hitting[1] && p[0].alive && in_cone(p[1], p[0])) {
            hit1 = true;
            hx1 = (p[0].x + p[1].x) / 2; hy1 = (p[0].y + p[1].y) / 2;
        }
        if (hit0) {
            p[1].hp--; p[0].hits++;
            // 击退：沿攻击方向推
            p[1].x = clampx(p[1].x + (int)((int64_t)p[0].ux * c.KB / 1024));
            p[1].y = clampy(p[1].y + (int)((int64_t)p[0].uy * c.KB / 1024));
            ev.push_back({t, EV_HIT, 0, 1, hx0, hy0});
        }
        if (hit1) {
            p[0].hp--; p[1].hits++;
            p[0].x = clampx(p[0].x + (int)((int64_t)p[1].ux * c.KB / 1024));
            p[0].y = clampy(p[0].y + (int)((int64_t)p[1].uy * c.KB / 1024));
            ev.push_back({t, EV_HIT, 1, 0, hx1, hy1});
        }

        // 4) 冷却
        for (int i = 0; i < 2; i++) {
            if (p[i].atk_cd > 0) p[i].atk_cd--;
            if (p[i].dash_cd > 0) p[i].dash_cd--;
        }

        // 4.5) 身体碰撞：重叠就沿连心线互相推开（各推一半）
        {
            int64_t dx = (int64_t)p[1].x - p[0].x, dy = (int64_t)p[1].y - p[0].y;
            int64_t d2 = dx * dx + dy * dy;
            int64_t minD = 2LL * c.BODY_R;
            if (p[0].alive && p[1].alive) {
                if (d2 == 0) {
                    p[0].x = clampx(p[0].x - c.BODY_R);
                    p[1].x = clampx(p[1].x + c.BODY_R);
                } else if (d2 < minD * minD) {
                    int64_t d = isqrt(d2);
                    int64_t push = (minD - d) / 2;
                    int ux = (int)(dx * 1024 / d), uy = (int)(dy * 1024 / d);
                    p[0].x = clampx(p[0].x - (int)((int64_t)ux * push / 1024));
                    p[0].y = clampy(p[0].y - (int)((int64_t)uy * push / 1024));
                    p[1].x = clampx(p[1].x + (int)((int64_t)ux * push / 1024));
                    p[1].y = clampy(p[1].y + (int)((int64_t)uy * push / 1024));
                }
            }
        }

        // 5) 塌陷
        if (t >= c.SHRINK_START && (t - c.SHRINK_START) % c.SHRINK_EVERY == 0) {
            int half = c.SHRINK_AMT / 2;
            int nx0 = zx0 + half, ny0 = zy0 + half;
            int nx1 = zx1 - half, ny1 = zy1 - half;
            if (nx1 - nx0 >= c.ZONE_MIN_W) { zx0 = nx0; zx1 = nx1; }
            if (ny1 - ny0 >= c.ZONE_MIN_H) { zy0 = ny0; zy1 = ny1; }
            ev.push_back({t, EV_SHRINK, -1, -1, zx1 - zx0, zy1 - zy0});
        }

        // 6) 判死：血量 / 出界
        for (int i = 0; i < 2; i++) {
            Player& a = p[i];
            if (!a.alive) continue;
            if (a.hp <= 0) {
                a.alive = false;
                ev.push_back({t, EV_DEAD, i, hit_by(i), a.x, a.y});
                p[1 - i].kills++;
            } else if (!in_zone(a.x, a.y)) {
                a.alive = false;
                ev.push_back({t, EV_OUT, i, -1, a.x, a.y});
            }
        }

        // 7) 终局
        if (!p[0].alive && !p[1].alive) { over = true; winner = -1; over_t = t; }
        else if (!p[0].alive) { over = true; winner = 1; over_t = t; }
        else if (!p[1].alive) { over = true; winner = 0; over_t = t; }
        else if (t + 1 >= c.MAX_STEPS) {
            over = true; over_t = t;
            winner = (p[0].hp > p[1].hp) ? 0 : (p[1].hp > p[0].hp ? 1 : -1);
        }
        if (over) {
            // 记录本步状态用于回放
            t++;
            return;
        }
        t++;
    }

    // 谁打死了 i（用于回放/解说）
    int hit_by(int i) const {
        for (int k = (int)ev.size() - 1; k >= 0; k--) {
            const Event& e = ev[k];
            if (e.type == EV_HIT && e.b == i) return e.a;
        }
        return -1;
    }
};

}  // namespace arena
