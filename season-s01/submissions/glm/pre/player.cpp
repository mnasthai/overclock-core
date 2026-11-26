// 超频核心 · 上半场驾驶程序 v1
// 策略：双导弹风筝 + 双霰弹近身斩杀 + 光刃补刀
// - 安全层：位置/前探三段均查地形与塌陷波次，脚下不安全即寻找幸存格子逃离
// - 走位：围绕目标保持理想距离，切向环绕；弹丸逼近时侧移躲避
// - 开火：顺序组——导弹在 2~12.4m，霰弹在 3.3m 内；远距余霰弹组用火控调度放弃
// - 近战：目标失衡或注意力<=30 且距离 <=2.15m 时出光刃
// - 防御：近距离来袭弹丸优先举盾，盾在冷却时急推闪避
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
// 弹丸侧移方向的滞回状态：避免来袭弹交替从我两侧掠过时侧移方向每步翻转
int dodge_side = 1, dodge_streak = 0;
// 防卡死：周期性检查净位移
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

// 高威胁弹种：值得举盾/急推应对（脉冲弹靠走位即可闪避）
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
        // 脚下即将塌陷/深渊：逃离到附近幸存最久的格子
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
        long long D = duel ? 7500 : 9000;
        int alive_enemies = 0;
        for (const auto& u : m.units)
            if (u.seat != m.seat && !dead[u.seat] && u.alive != 0) ++alive_enemies;
        if (!duel && alive_enemies >= 2 && self.ap < 70) D = 11500;
        if (self.attn < 25) D += 2500;
        bool press = (tgt.u->stagger_t > 0) || (tgt.u->attn <= 40);
        long long close_in = duel ? 4600 : 4200;
        if (press || r < close_in) D = 2100;
        if (r > D + 1600) { gx = tgt.x; gy = tgt.y; }
        else if (r < D - 1600) { gx = self.x - dx * 2; gy = self.y - dy * 2; }
        else {
            if (m.t >= next_flip) { orbit_sign = -orbit_sign; next_flip = m.t + 120 + (m.t % 70); }
            long long rx = self.x - tgt.x, ry = self.y - tgt.y;
            gx = self.x + (long long)orbit_sign * (-ry * 2);
            gy = self.y + (long long)orbit_sign * (rx * 2);
        }
    } else if (self.attn < 45) {
        // 无可见敌人且缺注意力：找安全散热节点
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

    // ---- 防卡死检测：有目标却原地不动时，强制切向脱困 ----
    if (stuck_mark < 0) { stuck_mark = m.t; stuck_x = self.x; stuck_y = self.y; }
    if (m.t - stuck_mark >= 40) {
        long long dxs = self.x - stuck_x, dys = self.y - stuck_y;
        if (dxs * dxs + dys * dys < 350 * 350 && tgt.valid && m.t > 60) stuck_until = m.t + 50;
        stuck_mark = m.t; stuck_x = self.x; stuck_y = self.y;
    }
    if (m.t < stuck_until && tgt.valid) {
        // 沿与目标方向垂直的方向走出死角
        long long rx = self.x - tgt.x, ry = self.y - tgt.y;
        gx = self.x + (long long)orbit_sign * (-ry * 3);
        gy = self.y + (long long)orbit_sign * (rx * 3);
    }

    // ---- 转向向量：目标方向 + 弹丸侧移/静止物排斥 ----
    double fx = (double)(gx - self.x), fy = (double)(gy - self.y);
    double fl = std::sqrt(fx * fx + fy * fy);
    if (fl > 1) { fx /= fl; fy /= fl; } else { fx = 0; fy = 0; }

    // ---- 边缘排斥：不背对深渊/墙作战（防击退坠渊） ----
    {
        int cc = (int)(self.x / m.cell), rr = (int)(self.y / m.cell);
        long long tgt_d2 = 0;
        if (tgt.valid) {
            long long tdx2 = tgt.x - self.x, tdy2 = tgt.y - self.y;
            tgt_d2 = tdx2 * tdx2 + tdy2 * tdy2;
        }
        double ew = (tgt.valid && tgt_d2 <= 7000 * 7000) ? 2.6 : 0.8; // 交战时更强
        for (int dr = -2; dr <= 2; ++dr) for (int dc = -2; dc <= 2; ++dc) {
            if (dc == 0 && dr == 0) continue;
            int col = cc + dc, row = rr + dr;
            if (!hazard(m, col, row, 8)) continue;
            double wx = -dc, wy = -dr;
            double wl = std::sqrt(wx * wx + wy * wy);
            if (wl < 1e-6) continue;
            double w = 1.0 - (wl - 1.0) / 3.0; // 距离 1 格 0.67，2 格 0.33，2.83 格 0
            if (w <= 0) continue;
            fx += (wx / wl) * w * ew;
            fy += (wy / wl) * w * ew;
        }
    }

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
            // 低速实体（浮雷等）：径向排斥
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
            // 每个弹丸都向远离弹道线的一侧侧移，方向经过滞回稳定
            double s = side;
            if (side != dodge_side) s = dodge_side * 0.3; // 弱化与当前侧移相反的推力
            fx += (-ny * s) * w * 2.2;
            fy += (nx * s) * w * 2.2;
        }
    }
    // 滞回更新：新方向需连续 4 步占优才切换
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
        for (int probe = 650; probe <= 1300; probe += 325) {
            long long qx = self.x + (long long)(ux * probe), qy = self.y + (long long)(uy * probe);
            if (!safe_pos(m, qx, qy, 25)) { ok = false; break; }
        }
        if (ok) { found = true; cdx = ux; cdy = uy; }
    }
    a.mx = (int)std::llround(cdx * 1e6);
    a.my = (int)std::llround(cdy * 1e6);

    // ---- 动作决策 ----
    if (self.mode == "FREE") {
        // 1) 近战：目标失衡/低注意力且贴身
        if (tgt.valid && self.melee_cd == 0 && self.attn >= 25) {
            long long dx = tgt.x - self.x, dy = tgt.y - self.y;
            long long dd = dx * dx + dy * dy;
            // 出刀前确认身后 1.6m 不是深渊：防被反打近战击退坠渊
            long long il = (long long)(std::sqrt((double)dd) + 0.5);
            long long bx = self.x, by = self.y;
            if (il > 100) { bx = self.x - dx * 1600 / il; by = self.y - dy * 1600 / il; }
            if (dd <= 2150 * 2150 && (tgt.u->stagger_t >= 6 || tgt.u->attn <= 30) &&
                safe_pos(m, bx, by, 8)) {
                a.act = 2; a.ax = (int)dx; a.ay = (int)dy;
                return a;
            }
        }
        // 2) 举盾：来袭弹丸已近
        if (threat_close && self.guard_cd == 0 && self.attn >= 20) {
            a.act = 4;
            double tl = std::sqrt(tdx * tdx + tdy * tdy);
            if (tl > 1) { a.ax = (int)std::llround(tdx * 1e6 / tl); a.ay = (int)std::llround(tdy * 1e6 / tl); }
            return a;
        }
        // 3) 急推闪避：弹丸已近且盾在冷却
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
        // 4) 开火 / 火控调度弃组
        if (tgt.valid && self.cast_cd == 0 && self.rech_cd == 0 && self.group_mask) {
            int pc = self.pc;
            int cap = m.loadouts[m.seat].cap;
            if (pc >= 0 && pc < cap && pc < (int)m.loadouts[m.seat].slots.size() &&
                (self.group_mask & (1 << pc))) {
                const std::string& g = m.loadouts[m.seat].slots[pc];
                long long dx = tgt.x - self.x, dy = tgt.y - self.y;
                long long dd = dx * dx + dy * dy;
                int lead = (g == "MISSILE") ? 4 : 2;
                long long axl = tgt.x + (long long)clamp_v(tgt.u->vx) * lead - self.x;
                long long ayl = tgt.y + (long long)clamp_v(tgt.u->vy) * lead - self.y;
                bool threat_near = false;
                for (const auto& p : m.entities) {
                    if (p.owner == m.seat) continue;
                    long long px = p.x - self.x, py = p.y - self.y;
                    if (px * px + py * py <= 3200 * 3200) { threat_near = true; break; }
                }
                if (g == "MISSILE" && dd <= 12400 * 12400 && self.attn >= (threat_near ? 37 : 22)) {
                    a.act = 1; a.ax = (int)axl; a.ay = (int)ayl;
                } else if (g == "SHOTGUN_PELLET" && dd <= 3600 * 3600 &&
                           self.attn >= (threat_near ? 39 : 24)) {
                    a.act = 1; a.ax = (int)axl; a.ay = (int)ayl;
                } else if (g == "SHOTGUN_PELLET" && dd > 5200 * 5200) {
                    // 霰弹组就绪且够不着（压制窗口外）：放弃余组立即回装，恢复导弹循环
                    bool press2 = (tgt.u->stagger_t > 0) || (tgt.u->attn <= 40);
                    int full = (1 << cap) - 1;
                    if (!press2 && self.group_mask != full) a.act = 5; // FIRE_CONTROL：弃组回装
                }
            }
        }
    }

    // 默认瞄准目标
    if (a.act == 0) {
        if (tgt.valid) { a.ax = (int)(tgt.x - self.x); a.ay = (int)(tgt.y - self.y); }
        else { a.ax = (int)std::llround(cdx * 1e6); a.ay = (int)std::llround(cdy * 1e6); }
    }
    return a;
}

int main() {
    return bot::run(decide);
}
