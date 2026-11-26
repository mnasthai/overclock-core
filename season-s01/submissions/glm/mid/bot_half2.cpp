// 超频核心 · 下半场驾驶程序 mid-v1
// 应对 RAIL/BAZOOKA 高冲击重型环境：
//   HEAVY_FRAME(250甲/85%冲击/60%击退) + PILE_BUNKER(失衡49伤) + KV_COMPRESS(15%注意力折扣)
//   火控组：[BAZOOKA,HIGH_IMPACT] / [RAIL_BEAM] / [MISSILE]  + FIRE_CONTROL 调度
//   远距：RAIL 即时穿盾 + MISSILE 跟踪；中距：补 BAZOOKA+HIGH_IMPACT(60冲击+击退×1.6)反推坠渊；
//   失衡：PILE_BUNKER 斩杀。安全层沿用上半场（塌陷前探+边缘排斥+侧移滞回+防卡死）。
#include "m1_bot.hpp"
#include <algorithm>
#include <cmath>

using bot::Match;
using bot::Action;

namespace {

long long lsx[4] = {0, 0, 0, 0}, lsy[4] = {0, 0, 0, 0};
int ls_step[4] = {-10000, -10000, -10000, -10000};
bool dead[4] = {false, false, false, false};
int orbit_sign = 1, next_flip = 0;
int dodge_side = 1, dodge_streak = 0;
long long stuck_x = -1, stuck_y = -1;
int stuck_mark = -1, stuck_until = 0;

bool hazard(const Match& m, int col, int row, int lookahead) {
    if (col < 0 || row < 0 || col >= m.cols || row >= m.rows) return true;
    char t = m.terrain[row][col];
    if (t == '~' || t == '#') return true;
    char w = m.waves[row][col];
    if (w != '.') {
        int wn = w - '0';
        if (wn <= m.wave) return true;
        long long at = (long long)m.shrink_start + (long long)wn * (long long)m.shrink_every;
        if (at - (long long)m.t <= lookahead) return true;
    }
    return false;
}

bool safe_pos(const Match& m, long long x, long long y, int lookahead) {
    static const int off[5][2] = {{0, 0}, {330, 330}, {-330, 330}, {330, -330}, {-330, -330}};
    for (auto& o : off) {
        long long px = x + o[0], py = y + o[1];
        if (px < 0 || py < 0) return false;
        if (hazard(m, (int)(px / m.cell), (int)(py / m.cell), lookahead)) return false;
    }
    return true;
}

int clamp_v(int v) { return v > 700 ? 700 : (v < -700 ? -700 : v); }

bool is_heavy_kind(const std::string& k) {
    return k == "MISSILE" || k == "BAZOOKA" || k == "SHOTGUN_PELLET" ||
           k == "GRAV_WELL" || k == "PROX_MINE";
}

struct Tgt {
    const bot::Unit* u = nullptr;
    long long x = 0, y = 0;
    int age = 99999;
    bool valid = false;
};

Tgt pick_target(const Match& m) {
    Tgt best;
    long long bd = -1;
    const auto& me = m.units[m.seat];
    for (const auto& u : m.units) {
        if (u.seat == m.seat) continue;
        if (u.alive == 0) { dead[u.seat] = true; continue; }
        long long px, py;
        int age;
        if (u.alive == 1 && u.vis == 1) {
            int dly = m.t - u.seen_t;
            if (dly < 0) dly = 0;
            if (dly > 8) dly = 8;
            px = u.x + (long long)clamp_v(u.vx) * dly;
            py = u.y + (long long)clamp_v(u.vy) * dly;
            lsx[u.seat] = px; lsy[u.seat] = py; ls_step[u.seat] = m.t;
            age = dly;
        } else {
            if (dead[u.seat]) continue;
            if (m.t - ls_step[u.seat] > 250) continue;
            px = lsx[u.seat]; py = lsy[u.seat];
            age = m.t - ls_step[u.seat];
        }
        long long dx = px - me.x, dy = py - me.y;
        long long dd = dx * dx + dy * dy;
        if (!best.valid || dd < bd) {
            bd = dd; best.u = &u; best.x = px; best.y = py; best.age = age; best.valid = true;
        }
    }
    return best;
}

// 组起始槽位：BAZOOKA 组在槽 0（占 0-1），RAIL 在槽 2，MISSILE 在槽 3
constexpr int SLOT_BAZ = 0, SLOT_RAIL = 2, SLOT_MIS = 3;
constexpr int COST_BAZ = 23, COST_RAIL = 22, COST_MIS = 10; // KV 折扣后
const int VALID_MASK = (1 << SLOT_BAZ) | (1 << SLOT_RAIL) | (1 << SLOT_MIS); // 1|4|8 = 13

} // namespace

bot::Action decide(const bot::Match& m) {
    const auto& self = m.units[m.seat];
    Action a;
    if (self.alive != 1) return a;

    bool duel = (int)m.units.size() == 2;
    Tgt tgt = pick_target(m);

    // ---- 目标点选择 ----
    long long gx = (long long)m.cols * m.cell / 2;
    long long gy = (long long)m.rows * m.cell / 2;

    if (!safe_pos(m, self.x, self.y, 45)) {
        long long best = -1;
        int cc = (int)(self.x / m.cell), rr = (int)(self.y / m.cell);
        for (int dr = -7; dr <= 7; ++dr) for (int dc = -7; dc <= 7; ++dc) {
            int col = cc + dc, row = rr + dr;
            if (col < 0 || row < 0 || col >= m.cols || row >= m.rows) continue;
            char t = m.terrain[row][col];
            if (t == '~' || t == '#') continue;
            char w = m.waves[row][col];
            long long tl = 1000000;
            if (w != '.') tl = (long long)m.shrink_start + (long long)(w - '0') * (long long)m.shrink_every - m.t;
            if (tl <= 25) continue;
            long long dist = std::abs(dc) + std::abs(dr);
            long long score = tl * 100 - dist * 400;
            if (score > best) {
                best = score;
                gx = (long long)col * m.cell + m.cell / 2;
                gy = (long long)row * m.cell + m.cell / 2;
            }
        }
    } else if (tgt.valid) {
        long long dx = tgt.x - self.x, dy = tgt.y - self.y;
        long long dd = dx * dx + dy * dy;
        long long r = (long long)(std::sqrt((double)dd) + 0.5);
        // 重型慢速：默认在 RAIL 射程边沿 11m 缠斗，避开对方 BAZOOKA(14m) 最佳区
        long long D = duel ? 10500 : 11500;
        int alive_enemies = 0;
        for (const auto& u : m.units)
            if (u.seat != m.seat && !dead[u.seat] && u.alive != 0) ++alive_enemies;
        if (!duel && alive_enemies >= 2 && self.ap < 150) D = 12500;
        if (self.attn < 25) D += 2500;
        bool press = (tgt.u->stagger_t > 0) || (tgt.u->attn <= 40);
        long long close_in = 4000;
        if (press || r < close_in) D = 1200; // 贴脸 PILE 射程
        if (r > D + 1800) { gx = tgt.x; gy = tgt.y; }
        else if (r < D - 1800) { gx = self.x - dx * 2; gy = self.y - dy * 2; }
        else {
            if (m.t >= next_flip) { orbit_sign = -orbit_sign; next_flip = m.t + 120 + (m.t % 70); }
            long long rx = self.x - tgt.x, ry = self.y - tgt.y;
            gx = self.x + (long long)orbit_sign * (-ry * 2);
            gy = self.y + (long long)orbit_sign * (rx * 2);
        }
    } else if (self.attn < 45) {
        long long bd = -1;
        for (int row = 0; row < m.rows; ++row) for (int col = 0; col < m.cols; ++col) {
            if (m.terrain[row][col] != '*') continue;
            if (hazard(m, col, row, 20)) continue;
            long long px = (long long)col * m.cell + m.cell / 2 - self.x;
            long long py = (long long)row * m.cell + m.cell / 2 - self.y;
            long long dd = px * px + py * py;
            if (bd < 0 || dd < bd) {
                bd = dd;
                gx = (long long)col * m.cell + m.cell / 2;
                gy = (long long)row * m.cell + m.cell / 2;
            }
        }
    }

    // ---- 防卡死检测 ----
    if (stuck_mark < 0) { stuck_mark = m.t; stuck_x = self.x; stuck_y = self.y; }
    if (m.t - stuck_mark >= 40) {
        long long dxs = self.x - stuck_x, dys = self.y - stuck_y;
        if (dxs * dxs + dys * dys < 280 * 280 && tgt.valid && m.t > 60) stuck_until = m.t + 50;
        stuck_mark = m.t; stuck_x = self.x; stuck_y = self.y;
    }
    if (m.t < stuck_until && tgt.valid) {
        long long rx = self.x - tgt.x, ry = self.y - tgt.y;
        gx = self.x + (long long)orbit_sign * (-ry * 3);
        gy = self.y + (long long)orbit_sign * (rx * 3);
    }

    // ---- 转向向量 ----
    double fx = (double)(gx - self.x), fy = (double)(gy - self.y);
    double fl = std::sqrt(fx * fx + fy * fy);
    if (fl > 1) { fx /= fl; fy /= fl; } else { fx = 0; fy = 0; }

    // ---- 边缘排斥：防 BAZOOKA 击退坠渊（重型 60% 击退仍危险，须保持 >1.5m 离渊） ----
    bool kb_safe = true; // 被击退方向（背离目标）2m 内安全 → 可安全蓄力
    if (tgt.valid) {
        long long tdxk = tgt.x - self.x, tdyk = tgt.y - self.y;
        long long il = (long long)(std::sqrt((double)(tdxk * tdxk + tdyk * tdyk)) + 0.5);
        if (il > 100) {
            for (int back = 1500; back <= 3000; back += 1500) {
                long long bx = self.x - tdxk * back / il, by = self.y - tdyk * back / il;
                if (!safe_pos(m, bx, by, 8)) { kb_safe = false; break; }
            }
        }
    }
    {
        int cc = (int)(self.x / m.cell), rr = (int)(self.y / m.cell);
        long long tgt_d2 = 0;
        if (tgt.valid) {
            long long tdx2 = tgt.x - self.x, tdy2 = tgt.y - self.y;
            tgt_d2 = tdx2 * tdx2 + tdy2 * tdy2;
        }
        double ew = (tgt.valid && tgt_d2 <= 8000 * 8000) ? 4.5 : 1.5;
        for (int dr = -3; dr <= 3; ++dr) for (int dc = -3; dc <= 3; ++dc) {
            if (dc == 0 && dr == 0) continue;
            int col = cc + dc, row = rr + dr;
            if (!hazard(m, col, row, 8)) continue;
            double wx = -dc, wy = -dr;
            double wl = std::sqrt(wx * wx + wy * wy);
            if (wl < 1e-6) continue;
            double w = 1.0 - (wl - 1.0) / 4.5;
            if (w <= 0) continue;
            fx += (wx / wl) * w * ew;
            fy += (wy / wl) * w * ew;
        }
    }

    // ---- 弹丸侧移 + 静止物排斥 ----
    bool threat_close = false;
    double tdx = 0, tdy = 0;
    double strongest_w = 0;
    int strongest_side = 0;
    for (const auto& p : m.entities) {
        if (p.owner == m.seat) continue;
        int dly = m.t - m.seen;
        if (dly < 0) dly = 0;
        if (dly > 6) dly = 6;
        long long px = p.x + (long long)p.vx * dly - self.x;
        long long py = p.y + (long long)p.vy * dly - self.y;
        long long pd2 = px * px + py * py;
        long long vm2 = (long long)p.vx * p.vx + (long long)p.vy * p.vy;
        if (vm2 < 400) {
            if (pd2 <= 1600 * 1600 && pd2 > 1) {
                double d = std::sqrt((double)pd2);
                double w = 1.0 - d / 1600.0;
                fx += (px / d) * w * 2.5;
                fy += (py / d) * w * 2.5;
            }
            continue;
        }
        long long dot = (long long)p.vx * px + (long long)p.vy * py;
        if (dot <= 0) continue;
        if (pd2 <= 1100 * 1100 && is_heavy_kind(p.kind)) {
            threat_close = true; tdx = (double)px; tdy = (double)py;
        }
        if (pd2 <= 3600 * 3600) {
            double w = 1.0 - std::sqrt((double)pd2) / 3600.0;
            double vlen = std::sqrt((double)vm2);
            double nx = p.vx / vlen, ny = p.vy / vlen;
            double cross = p.vx * (double)py - p.vy * (double)px;
            int side = cross > 0 ? 1 : -1;
            if (w > strongest_w) { strongest_w = w; strongest_side = side; }
            double s = side;
            if (side != dodge_side) s = dodge_side * 0.3;
            fx += (-ny * s) * w * 2.2;
            fy += (nx * s) * w * 2.2;
        }
    }
    if (strongest_w > 0.4) {
        if (strongest_side != dodge_side) {
            if (++dodge_streak >= 4) { dodge_side = strongest_side; dodge_streak = 0; }
        } else {
            dodge_streak = 0;
        }
    }

    double l2 = std::sqrt(fx * fx + fy * fy);
    if (l2 > 1e-6) { fx /= l2; fy /= l2; }
    double base = std::atan2(fy, fx);
    double cdx = 0, cdy = 0;
    bool found = false;
    for (int k = 0; k < 16 && !found; ++k) {
        double ang = base + ((k % 2 == 0) ? 1.0 : -1.0) * ((k / 2) * 0.38);
        double ux = std::cos(ang), uy = std::sin(ang);
        bool ok = true;
        for (int probe = 500; probe <= 1100; probe += 300) { // 重型短步幅
            long long qx = self.x + (long long)(ux * probe), qy = self.y + (long long)(uy * probe);
            if (!safe_pos(m, qx, qy, 25)) { ok = false; break; }
        }
        if (ok) { found = true; cdx = ux; cdy = uy; }
    }
    a.mx = (int)std::llround(cdx * 1e6);
    a.my = (int)std::llround(cdy * 1e6);

    // ---- 动作决策 ----
    if (self.mode == "FREE") {
        // 1) PILE_BUNKER 斩杀：目标失衡≥9步(覆盖 8 起手)或注意力≤30，距离≤1.3m
        if (tgt.valid && self.melee_cd == 0 && self.attn >= 25) {
            long long dx = tgt.x - self.x, dy = tgt.y - self.y;
            long long dd = dx * dx + dy * dy;
            if (dd <= 1300 * 1300 && (tgt.u->stagger_t >= 9 || tgt.u->attn <= 30)) {
                long long il = (long long)(std::sqrt((double)dd) + 0.5);
                long long bx = self.x, by = self.y;
                if (il > 100) { bx = self.x - dx * 1600 / il; by = self.y - dy * 1600 / il; }
                if (safe_pos(m, bx, by, 8)) {
                    a.act = 2; a.ax = (int)dx; a.ay = (int)dy;
                    return a;
                }
            }
        }
        // 2) 举盾（仅高威胁弹种；RAIL 无法挡，靠装甲硬吃）
        if (threat_close && self.guard_cd == 0 && self.attn >= 20) {
            a.act = 4;
            double tl = std::sqrt(tdx * tdx + tdy * tdy);
            if (tl > 1) { a.ax = (int)std::llround(tdx * 1e6 / tl); a.ay = (int)std::llround(tdy * 1e6 / tl); }
            return a;
        }
        // 3) 急推闪避（盾冷却时）
        if (threat_close && self.guard_cd > 0 && self.qb_cd == 0 && self.attn >= 18) {
            double tl = std::sqrt(tdx * tdx + tdy * tdy);
            if (tl > 1) {
                double nx = tdx / tl, ny = tdy / tl;
                for (int si = 0; si < 2; ++si) {
                    double s = (si == 0) ? (double)orbit_sign : -(double)orbit_sign;
                    double qx = -ny * s, qy = nx * s;
                    long long lx = self.x + (long long)(qx * 1200), ly = self.y + (long long)(qy * 1200);
                    if (safe_pos(m, lx, ly, 15)) {
                        a.act = 3;
                        a.ax = (int)std::llround(qx * 1e6);
                        a.ay = (int)std::llround(qy * 1e6);
                        return a;
                    }
                }
            }
        }
        // 4) 开火：FIRE_CONTROL 调度——按距离选最佳未用组
        if (tgt.valid && self.cast_cd == 0 && self.rech_cd == 0 && self.group_mask) {
            long long dx = tgt.x - self.x, dy = tgt.y - self.y;
            long long dd = dx * dx + dy * dy;
            long long dist = (long long)(std::sqrt((double)dd) + 0.5);
            bool threat_near = false;
            for (const auto& p : m.entities) {
                if (p.owner == m.seat) continue;
                long long px = p.x - self.x, py = p.y - self.y;
                if (px * px + py * py <= 3200 * 3200) { threat_near = true; break; }
            }
            int gm = self.group_mask;
            int pc = self.pc;
            bool baz_ok = (dist >= 3500 && dist <= 13000) && kb_safe;
            bool rail_ok = (dist >= 1200 && dist <= 13500) && kb_safe;
            bool mis_ok = (dist >= 1200 && dist <= 12500);
            int chosen = -1;
            if (baz_ok && (gm & (1 << SLOT_BAZ)) && self.attn >= COST_BAZ + 10 + (threat_near ? 6 : 0)) {
                chosen = SLOT_BAZ;
            } else if (rail_ok && (gm & (1 << SLOT_RAIL)) && self.attn >= COST_RAIL + 10 + (threat_near ? 6 : 0)) {
                chosen = SLOT_RAIL;
            } else if (mis_ok && (gm & (1 << SLOT_MIS)) && self.attn >= COST_MIS + 10 + (threat_near ? 6 : 0)) {
                chosen = SLOT_MIS;
            }
            if (chosen >= 0) {
                int lead;
                if (chosen == SLOT_BAZ) lead = std::max(8, (int)(dist / 250));
                else if (chosen == SLOT_RAIL) lead = 2;
                else lead = 3;
                long long axl = tgt.x + (long long)clamp_v(tgt.u->vx) * lead - self.x;
                long long ayl = tgt.y + (long long)clamp_v(tgt.u->vy) * lead - self.y;
                a.act = (chosen == pc) ? 1 : (10 + chosen);
                a.ax = (int)axl; a.ay = (int)ayl;
                return a;
            }
            // 5) 射程外有余组：弃组回装
            if (gm != 0 && gm != VALID_MASK && self.attn >= 10) {
                a.act = 5;
                return a;
            }
        }
    }

    if (a.act == 0) {
        if (tgt.valid) { a.ax = (int)(tgt.x - self.x); a.ay = (int)(tgt.y - self.y); }
        else { a.ax = (int)std::llround(cdx * 1e6); a.ay = (int)std::llround(cdy * 1e6); }
    }
    return a;
}

int main() {
    return bot::run(decide);
}
