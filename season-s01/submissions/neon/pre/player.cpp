#include "m1_bot.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr double PI = 3.14159265358979323846;
constexpr int MECH_R = 400;

struct Vec2 {
    double x = 0.0, y = 0.0;
    Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(double s) const { return {x * s, y * s}; }
};

inline double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
inline double norm2(Vec2 a) { return a.x * a.x + a.y * a.y; }
inline double norm(Vec2 a) { return std::sqrt(norm2(a)); }
inline Vec2 unit(Vec2 a) {
    double n = norm(a);
    return n > 1e-6 ? Vec2{a.x / n, a.y / n} : Vec2{1.0, 0.0};
}

inline int clamp_dir(double v) {
    if (v > 1000000.0) return 1000000;
    if (v < -1000000.0) return -1000000;
    return static_cast<int>(std::llround(v));
}

struct WeaponSpec {
    int attn = 6;
    int dmg = 4;
    int imp = 12;
    int windup = 0;
    int ideal_range = 6000;
    int max_range = 9000;
    double speed = 1048.0;
    double radius = 80.0;
    double aoe = 0.0;
    bool hitscan = false;
    bool tracking = false;
    bool deploy = false;
};

WeaponSpec base_spec(const std::string& id) {
    if (id == "PULSE_RIFLE")    return {6,  4, 12, 0, 6000,  9000, 1048.0, 80.0,   0.0, false, false, false};
    if (id == "SHOTGUN_PELLET") return {14, 9, 30, 0, 3500,  5500,  950.0, 65.0,   0.0, false, false, false};
    if (id == "BAZOOKA")        return {18,10, 42, 3, 9500, 14000,  520.0,140.0,1600.0, false, false, false};
    if (id == "RAIL_BEAM")      return {26,18, 36, 4,14000, 14000,    0.0, 60.0,   0.0, true,  false, false};
    if (id == "MISSILE")        return {12, 6, 20, 0,12000, 13000,  545.0,100.0,   0.0, false, true,  false};
    if (id == "PROX_MINE")      return {14, 8, 38, 0, 2500,  3500,  400.0,120.0,1500.0, false, false, false};
    if (id == "GRAV_WELL")      return {20, 2, 16, 3, 8000, 12000,  480.0,120.0,2600.0, false, false, false};
    if (id == "DRONE_POD")      return {24,20, 50, 0, 9000, 12000,    0.0,250.0,   0.0, false, false, true};
    if (id == "PRISM_WALL")     return {14, 0,  0, 0, 3000,  4000,    0.0,200.0,   0.0, false, false, true};
    if (id == "PHASE_ANCHOR")   return {18, 0,  0, 0, 7000,  8000, 1100.0,100.0,   0.0, false, false, false};
    return {};
}

bool is_modifier(const std::string& s) {
    return s == "HIGH_VEL" || s == "HIGH_IMPACT" || s == "RICOCHET_MOD" || s == "PIERCE";
}
bool is_trigger_or_flow(const std::string& s) {
    return s == "DUAL_SALVO" || s == "TRIG_IMPACT" || s == "TRIG_TIMER" || s == "TRIG_TRAIL";
}
bool is_trail_repeat(const std::string& s) {
    return s == "PULSE_RIFLE" || s == "SHOTGUN_PELLET" || s == "MISSILE" || s == "PROX_MINE";
}
int plugin_attn(const std::string& s) {
    if (s == "HIGH_VEL") return 6;
    if (s == "HIGH_IMPACT") return 10;
    if (s == "RICOCHET_MOD") return 5;
    if (s == "PIERCE") return 8;
    if (s == "DUAL_SALVO") return 8;
    if (s == "TRIG_IMPACT") return 10;
    if (s == "TRIG_TIMER") return 8;
    if (s == "TRIG_TRAIL") return 12;
    return 0;
}

struct FireGroup {
    int slot = 0;
    std::string root, plugin, child;
    int attn = 0;
    int dmg = 0;
    int imp = 0;
    int windup = 0;
    int ideal_range = 6000;
    int max_range = 9000;
    double speed = 1048.0;
    double aoe = 0.0;
    bool hitscan = false;
    bool tracking = false;
    bool deploy = false;
    bool pierce_shield = false;
};

struct MemUnit {
    bool ever_seen = false;
    int last_vis_t = -999;
    int seen_t = -999;
    int alive = 1;
    double x = 0, y = 0, vx = 0, vy = 0;
    double aimx = 1024, aimy = 0;
    int ap = 200, attn = 100;
    std::string mode = "FREE";
    int ph = 0, cast_cd = 0, rech_cd = 0, qb_cd = 0, guard_cd = 0, melee_cd = 0;
    int stagger_t = 0, slow_t = 0, guard_t = 0, qb_iframe = 0;
    double est_x = 0, est_y = 0;
    int info_age = 999;
    bool fresh_visible = false;
};

struct Brain {
    bool initialized = false;
    int R = 0, C = 0, CELL = 500;
    int W = 24000, H = 16000;
    bool is_ffa = false;
    double spawn_x = 0, spawn_y = 0;
    double last_x = 0, last_y = 0;
    int stuck_ticks = 0;

    // Self hardware flags
    bool is_heavy = false;
    bool is_light = false;
    bool has_assault_qb = false;
    bool has_quick_qb = false;
    bool has_fire_ctrl = false;
    bool has_kv_compress = false;
    bool has_overcharge = false;
    bool has_buckler_ex = false;
    bool has_parry = false;
    double max_speed = 330.0;
    int melee_range = 2800;
    int melee_windup = 6;
    int melee_lunge = 1200;
    int melee_dmg = 22;

    std::vector<FireGroup> groups;
    std::array<bool, 4> enemy_has_rail{};
    std::array<bool, 4> enemy_has_bazooka{};
    std::array<bool, 4> enemy_has_shotgun{};
    std::array<bool, 4> enemy_has_parry{};
    std::array<bool, 4> enemy_is_heavy{};
    std::array<MemUnit, 4> mem{};

    // Grid data
    std::vector<int> collapse_wave;
    std::vector<int> safe_bfs;
    std::vector<int> vent_bfs;
    std::vector<int> target_bfs;
    int cached_wave = -99;
    int cached_future_wave = -99;
    double core_cx = 12000.0, core_cy = 8000.0;
    std::vector<Vec2> patrol_points;

    int idx(int r, int c) const { return r * C + c; }
    bool in_grid(int r, int c) const { return r >= 0 && r < R && c >= 0 && c < C; }

    bool cell_is_abyss(const bot::Match& m, int r, int c, int wave_check) const {
        if (!in_grid(r, c)) return true;
        if (m.terrain[r][c] == '~') return true;
        return collapse_wave[idx(r, c)] <= wave_check;
    }

    bool cell_walkable(const bot::Match& m, int r, int c, int wave_check) const {
        if (!in_grid(r, c)) return false;
        if (m.terrain[r][c] == '#' || m.terrain[r][c] == '~') return false;
        return collapse_wave[idx(r, c)] > wave_check;
    }

    bool point_in_abyss(const bot::Match& m, double x, double y, int wave_check) const {
        if (x < 0 || y < 0 || x >= W || y >= H) return true;
        int c = static_cast<int>(x) / CELL;
        int r = static_cast<int>(y) / CELL;
        return cell_is_abyss(m, r, c, wave_check);
    }

    bool circle_hits_wall(const bot::Match& m, double x, double y, double rad = 390.0) const {
        int c0 = std::max(0, static_cast<int>(std::floor((x - rad) / CELL)));
        int c1 = std::min(C - 1, static_cast<int>(std::floor((x + rad) / CELL)));
        int r0 = std::max(0, static_cast<int>(std::floor((y - rad) / CELL)));
        int r1 = std::min(R - 1, static_cast<int>(std::floor((y + rad) / CELL)));
        for (int r = r0; r <= r1; ++r) {
            for (int c = c0; c <= c1; ++c) {
                if (m.terrain[r][c] != '#') continue;
                double rx0 = c * CELL, ry0 = r * CELL;
                double rx1 = rx0 + CELL, ry1 = ry0 + CELL;
                double cx = std::max(rx0, std::min(x, rx1));
                double cy = std::max(ry0, std::min(y, ry1));
                double dx = x - cx, dy = y - cy;
                if (dx * dx + dy * dy < rad * rad) return true;
            }
        }
        return false;
    }

    bool point_safe(const bot::Match& m, double x, double y, int wave_check, double wall_pad = 380.0) const {
        if (point_in_abyss(m, x, y, wave_check)) return false;
        if (circle_hits_wall(m, x, y, wall_pad)) return false;
        return true;
    }

    double dist_to_abyss_mm(const bot::Match& m, double x, double y, int wave_check, int max_cells = 4) const {
        if (point_in_abyss(m, x, y, wave_check)) return 0.0;
        int cc = static_cast<int>(x) / CELL;
        int rr = static_cast<int>(y) / CELL;
        double best2 = 1e18;
        for (int r = rr - max_cells; r <= rr + max_cells; ++r) {
            for (int c = cc - max_cells; c <= cc + max_cells; ++c) {
                if (!cell_is_abyss(m, r, c, wave_check)) continue;
                double rx0 = c * CELL, ry0 = r * CELL;
                double rx1 = rx0 + CELL, ry1 = ry0 + CELL;
                double cx = std::max(rx0, std::min(x, rx1));
                double cy = std::max(ry0, std::min(y, ry1));
                double d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                if (d2 < best2) best2 = d2;
            }
        }
        return best2 < 1e17 ? std::sqrt(best2) : (max_cells + 1) * CELL;
    }

    bool has_los(const bot::Match& m, double x0, double y0, double x1, double y1, bool check_prism = true) const {
        double dx = x1 - x0, dy = y1 - y0;
        double dist = std::hypot(dx, dy);
        if (dist < 1.0) return true;
        int steps = std::max(2, static_cast<int>(dist / 120.0));
        for (int i = 1; i < steps; ++i) {
            double t = static_cast<double>(i) / steps;
            double x = x0 + dx * t, y = y0 + dy * t;
            if (x < 0 || y < 0 || x >= W || y >= H) return false;
            int c = static_cast<int>(x) / CELL;
            int r = static_cast<int>(y) / CELL;
            if (m.terrain[r][c] == '#') return false;
        }
        if (check_prism) {
            for (const auto& e : m.entities) {
                if (e.kind != "PRISM_WALL") continue;
                double px = e.x - x0, py = e.y - y0;
                double proj = (px * dx + py * dy) / (dist * dist);
                if (proj > 0.05 && proj < 0.95) {
                    double cx = x0 + dx * proj, cy = y0 + dy * proj;
                    if (std::hypot(e.x - cx, e.y - cy) < 1250.0) return false;
                }
            }
        }
        return true;
    }

    void parse_pipeline(const bot::Loadout& ld) {
        groups.clear();
        const auto& sl = ld.slots;
        int n = static_cast<int>(sl.size());
        int i = 0;
        while (i < n) {
            if (sl[i] == "EMPTY") { ++i; continue; }
            FireGroup g;
            g.slot = i;
            g.root = sl[i++];
            WeaponSpec sp = base_spec(g.root);
            g.attn = sp.attn; g.dmg = sp.dmg; g.imp = sp.imp;
            g.windup = sp.windup; g.ideal_range = sp.ideal_range;
            g.max_range = sp.max_range; g.speed = sp.speed;
            g.aoe = sp.aoe; g.hitscan = sp.hitscan;
            g.tracking = sp.tracking; g.deploy = sp.deploy;
            g.pierce_shield = (g.root == "RAIL_BEAM");

            if (i < n && (is_modifier(sl[i]) || is_trigger_or_flow(sl[i]))) {
                g.plugin = sl[i++];
                g.attn += plugin_attn(g.plugin);
                if (g.plugin == "HIGH_VEL") {
                    g.speed *= 1.45;
                    if (g.root != "PROX_MINE" && g.root != "PHASE_ANCHOR") {
                        g.ideal_range = static_cast<int>(g.ideal_range * 1.35);
                        g.max_range = static_cast<int>(g.max_range * 1.35);
                    }
                } else if (g.plugin == "HIGH_IMPACT") {
                    g.imp += 18; g.aoe *= 1.5; g.speed *= 0.75;
                } else if (is_trigger_or_flow(g.plugin) && i < n) {
                    g.child = sl[i++];
                    WeaponSpec csp = base_spec(g.child);
                    int mult = (g.plugin == "TRIG_TRAIL" && g.root != "PHASE_ANCHOR" && is_trail_repeat(g.child)) ? 2 : 1;
                    g.attn += csp.attn * mult;
                    g.dmg += csp.dmg * mult;
                    g.imp += csp.imp * mult;
                    g.windup = std::max(g.windup, csp.windup);
                    if (g.child == "RAIL_BEAM") g.pierce_shield = true;
                }
            }
            if (has_kv_compress) g.attn -= (g.attn * 15) / 100;
            if (has_overcharge && g.dmg >= 6 && !g.deploy) g.dmg += std::max(1, g.dmg / 10);
            groups.push_back(g);
        }
    }

    void init(const bot::Match& m) {
        R = m.rows; C = m.cols; CELL = m.cell;
        W = C * CELL; H = R * CELL;
        is_ffa = (m.units.size() > 2);
        spawn_x = m.units[m.seat].x;
        spawn_y = m.units[m.seat].y;
        last_x = spawn_x; last_y = spawn_y;

        const auto& my_ld = m.loadouts[m.seat];
        is_heavy = (my_ld.frame_id == "HEAVY_FRAME");
        is_light = (my_ld.frame_id == "LIGHT_FRAME");
        has_assault_qb = (my_ld.booster_id == "ASSAULT_BOOSTER");
        has_quick_qb = (my_ld.booster_id == "QUICK_BOOSTER");
        max_speed = is_heavy ? 330.0 : (is_light ? 440.0 : 385.0);

        for (const auto& os : my_ld.os) {
            if (os == "FIRE_CONTROL") has_fire_ctrl = true;
            if (os == "KV_COMPRESS") has_kv_compress = true;
            if (os == "OVERCHARGE_CORE") has_overcharge = true;
            if (os == "BUCKLER_EX") has_buckler_ex = true;
            if (os == "PARRY_REPLY") has_parry = true;
        }
        if (my_ld.melee_id == "PILE_BUNKER") {
            melee_range = 1350; melee_windup = 8; melee_lunge = 0; melee_dmg = 35;
        } else if (my_ld.melee_id == "LASER_WHIP") {
            melee_range = 2450; melee_windup = 5; melee_lunge = 0; melee_dmg = 16;
        } else {
            melee_range = 2800; melee_windup = 6; melee_lunge = 1200; melee_dmg = 22;
        }
        if (has_overcharge) melee_dmg += std::max(1, melee_dmg / 10);
        parse_pipeline(my_ld);

        for (int s = 0; s < static_cast<int>(m.loadouts.size()); ++s) {
            const auto& ld = m.loadouts[s];
            enemy_is_heavy[s] = (ld.frame_id == "HEAVY_FRAME");
            for (const auto& os : ld.os) {
                if (os == "PARRY_REPLY") enemy_has_parry[s] = true;
            }
            for (const auto& sl : ld.slots) {
                if (sl == "RAIL_BEAM") enemy_has_rail[s] = true;
                if (sl == "BAZOOKA") enemy_has_bazooka[s] = true;
                if (sl == "SHOTGUN_PELLET") enemy_has_shotgun[s] = true;
            }
        }

        collapse_wave.assign(R * C, 99);
        double sx = 0, sy = 0;
        int sc = 0;
        int min_cr = R, max_cr = 0, min_cc = C, max_cc = 0;
        for (int r = 0; r < R; ++r) {
            for (int c = 0; c < C; ++c) {
                char ch = m.waves[r][c];
                collapse_wave[idx(r, c)] = (ch >= '0' && ch <= '5') ? (ch - '0') : 99;
                if (m.terrain[r][c] != '#' && m.terrain[r][c] != '~' && collapse_wave[idx(r, c)] == 99) {
                    sx += (c + 0.5) * CELL;
                    sy += (r + 0.5) * CELL;
                    ++sc;
                    min_cr = std::min(min_cr, r); max_cr = std::max(max_cr, r);
                    min_cc = std::min(min_cc, c); max_cc = std::max(max_cc, c);
                }
            }
        }
        if (sc > 0) { core_cx = sx / sc; core_cy = sy / sc; }
        else { core_cx = W * 0.5; core_cy = H * 0.5; }

        patrol_points.clear();
        if (sc > 0) {
            double x_left = (min_cc + 1.5) * CELL;
            double x_right = (max_cc - 0.5) * CELL;
            double y_top = (min_cr + 1.5) * CELL;
            double y_bot = (max_cr - 0.5) * CELL;
            if (spawn_x < core_cx) {
                patrol_points.push_back({core_cx, core_cy});
                patrol_points.push_back({x_right, core_cy});
                patrol_points.push_back({core_cx, y_top});
                patrol_points.push_back({x_left, core_cy});
                patrol_points.push_back({core_cx, y_bot});
            } else {
                patrol_points.push_back({core_cx, core_cy});
                patrol_points.push_back({x_left, core_cy});
                patrol_points.push_back({core_cx, y_bot});
                patrol_points.push_back({x_right, core_cy});
                patrol_points.push_back({core_cx, y_top});
            }
        } else {
            patrol_points.push_back({core_cx, core_cy});
        }

        safe_bfs.assign(R * C, 9999);
        vent_bfs.assign(R * C, 9999);
        target_bfs.assign(R * C, 9999);
        initialized = true;
    }

    int next_collapse_wave_soon(const bot::Match& m, int lookahead_steps = 42) const {
        int w = m.wave;
        int future_t = m.t + lookahead_steps;
        if (future_t >= m.shrink_start) {
            int nw = (future_t - m.shrink_start) / m.shrink_every;
            if (nw > 5) nw = 5;
            if (nw > w) w = nw;
        }
        return w;
    }

    void update_wave_fields(const bot::Match& m, int fw) {
        if (cached_wave == m.wave && cached_future_wave == fw) return;
        cached_wave = m.wave;
        cached_future_wave = fw;

        safe_bfs.assign(R * C, 9999);
        std::queue<int> q;
        for (int r = 0; r < R; ++r) {
            for (int c = 0; c < C; ++c) {
                if (cell_walkable(m, r, c, fw) && collapse_wave[idx(r, c)] == 99) {
                    safe_bfs[idx(r, c)] = 0;
                    q.push(idx(r, c));
                }
            }
        }
        if (q.empty()) {
            for (int r = 0; r < R; ++r) {
                for (int c = 0; c < C; ++c) {
                    if (cell_walkable(m, r, c, fw)) {
                        safe_bfs[idx(r, c)] = 0;
                        q.push(idx(r, c));
                    }
                }
            }
        }
        const int dr[4] = {-1, 1, 0, 0}, dc[4] = {0, 0, -1, 1};
        while (!q.empty()) {
            int u = q.front(); q.pop();
            int r = u / C, c = u % C, d = safe_bfs[u] + 1;
            for (int k = 0; k < 4; ++k) {
                int nr = r + dr[k], nc = c + dc[k];
                if (cell_walkable(m, nr, nc, m.wave) && safe_bfs[idx(nr, nc)] > d) {
                    safe_bfs[idx(nr, nc)] = d;
                    q.push(idx(nr, nc));
                }
            }
        }

        vent_bfs.assign(R * C, 9999);
        for (int r = 0; r < R; ++r) {
            for (int c = 0; c < C; ++c) {
                if (m.terrain[r][c] == '*' && cell_walkable(m, r, c, fw)) {
                    vent_bfs[idx(r, c)] = 0;
                    q.push(idx(r, c));
                }
            }
        }
        while (!q.empty()) {
            int u = q.front(); q.pop();
            int r = u / C, c = u % C, d = vent_bfs[u] + 1;
            for (int k = 0; k < 4; ++k) {
                int nr = r + dr[k], nc = c + dc[k];
                if (cell_walkable(m, nr, nc, fw) && vent_bfs[idx(nr, nc)] > d) {
                    vent_bfs[idx(nr, nc)] = d;
                    q.push(idx(nr, nc));
                }
            }
        }
    }

    void compute_target_bfs(const bot::Match& m, double tx, double ty, int fw) {
        target_bfs.assign(R * C, 9999);
        int tc = std::max(0, std::min(C - 1, static_cast<int>(tx) / CELL));
        int tr = std::max(0, std::min(R - 1, static_cast<int>(ty) / CELL));
        std::queue<int> q;
        for (int rad = 0; rad <= 4 && q.empty(); ++rad) {
            for (int r = tr - rad; r <= tr + rad; ++r) {
                for (int c = tc - rad; c <= tc + rad; ++c) {
                    if (cell_walkable(m, r, c, m.wave)) {
                        target_bfs[idx(r, c)] = 0;
                        q.push(idx(r, c));
                    }
                }
            }
        }
        const int dr[4] = {-1, 1, 0, 0}, dc[4] = {0, 0, -1, 1};
        while (!q.empty()) {
            int u = q.front(); q.pop();
            int r = u / C, c = u % C;
            for (int k = 0; k < 4; ++k) {
                int nr = r + dr[k], nc = c + dc[k];
                if (cell_walkable(m, nr, nc, m.wave)) {
                    int step_cost = (collapse_wave[idx(nr, nc)] <= fw) ? 2 : 1;
                    if (target_bfs[idx(nr, nc)] > target_bfs[u] + step_cost) {
                        target_bfs[idx(nr, nc)] = target_bfs[u] + step_cost;
                        q.push(idx(nr, nc));
                    }
                }
            }
        }
    }

    Vec2 trace_bfs_step(const bot::Match& m, const std::vector<int>& field, double x, double y) const {
        int r = std::max(0, std::min(R - 1, static_cast<int>(y) / CELL));
        int c = std::max(0, std::min(C - 1, static_cast<int>(x) / CELL));
        const int dr[4] = {-1, 1, 0, 0}, dc[4] = {0, 0, -1, 1};
        int cur_d = field[idx(r, c)];
        if (cur_d <= 0 || cur_d >= 9000) return {0.0, 0.0};
        int br = r, bc = c, bd = cur_d;
        for (int k = 0; k < 4; ++k) {
            int nr = r + dr[k], nc = c + dc[k];
            if (in_grid(nr, nc) && field[idx(nr, nc)] < bd) {
                bd = field[idx(nr, nc)];
                br = nr; bc = nc;
            }
        }
        if (br == r && bc == c) return {0.0, 0.0};
        // Step one more cell along gradient if clear
        int r2 = br, c2 = bc, bd2 = bd;
        for (int k = 0; k < 4; ++k) {
            int nr = br + dr[k], nc = bc + dc[k];
            if (in_grid(nr, nc) && field[idx(nr, nc)] < bd2) {
                bd2 = field[idx(nr, nc)];
                r2 = nr; c2 = nc;
            }
        }
        return unit({(c2 + 0.5) * CELL - x, (r2 + 0.5) * CELL - y});
    }

    void update_memory(const bot::Match& m) {
        for (int s = 0; s < static_cast<int>(m.units.size()); ++s) {
            const auto& u = m.units[s];
            auto& mu = mem[s];
            mu.alive = u.alive;
            mu.fresh_visible = false;
            if (u.alive == 0) continue;
            if (u.alive == 1 && u.vis == 1) {
                mu.ever_seen = true;
                mu.last_vis_t = m.t;
                mu.seen_t = u.seen_t;
                mu.x = u.x; mu.y = u.y;
                mu.vx = u.vx; mu.vy = u.vy;
                mu.aimx = u.aimx; mu.aimy = u.aimy;
                mu.ap = u.ap; mu.attn = u.attn;
                mu.mode = u.mode;
                mu.ph = u.ph;
                mu.cast_cd = u.cast_cd; mu.rech_cd = u.rech_cd;
                mu.qb_cd = u.qb_cd; mu.guard_cd = u.guard_cd; mu.melee_cd = u.melee_cd;
                mu.stagger_t = u.stagger_t; mu.slow_t = u.slow_t;
                mu.guard_t = u.guard_t; mu.qb_iframe = u.qb_iframe;
                mu.fresh_visible = true;
            } else if (m.recon_contacts[s].seen_t > mu.seen_t) {
                mu.ever_seen = true;
                mu.seen_t = m.recon_contacts[s].seen_t;
                mu.x = m.recon_contacts[s].x;
                mu.y = m.recon_contacts[s].y;
                mu.vx = 0; mu.vy = 0;
            }
        }
        for (const auto& e : m.entities) {
            if (e.owner == m.seat || e.owner < 0 || e.owner >= static_cast<int>(m.units.size())) continue;
            auto& mu = mem[e.owner];
            if (mu.alive == 0 || mu.fresh_visible) continue;
            int spawn_t = m.seen - e.age;
            if (e.age <= 6 && spawn_t > mu.seen_t && e.kind != "DRONE_POD" && e.kind != "PRISM_WALL") {
                double sx = e.x - e.vx * e.age;
                double sy = e.y - e.vy * e.age;
                if (sx > 0 && sy > 0 && sx < W && sy < H) {
                    mu.ever_seen = true;
                    mu.seen_t = spawn_t;
                    mu.x = sx; mu.y = sy;
                    mu.vx = 0; mu.vy = 0;
                }
            }
        }
        for (int s = 0; s < static_cast<int>(m.units.size()); ++s) {
            auto& mu = mem[s];
            if (!mu.ever_seen || mu.alive == 0) {
                mu.info_age = 999;
                continue;
            }
            mu.info_age = std::max(0, m.t - mu.seen_t);
            int ext_steps = std::min(mu.info_age, 5);
            double ex = mu.x, ey = mu.y;
            double damp = 1.0;
            if (mu.mode == "STAGGER" || mu.mode == "CAST_LOCK") damp = 0.2;
            else if (mu.mode == "GUARD") damp = 0.5;
            else if (mu.mode == "QB") damp = 0.45;
            for (int k = 0; k < ext_steps; ++k) {
                double nx = ex + mu.vx * damp;
                double ny = ey + mu.vy * damp;
                if (point_safe(m, nx, ny, m.wave, 350.0)) {
                    ex = nx; ey = ny;
                } else if (point_safe(m, ex + mu.vx * damp, ey, m.wave, 350.0)) {
                    ex += mu.vx * damp;
                } else if (point_safe(m, ex, ey + mu.vy * damp, m.wave, 350.0)) {
                    ey += mu.vy * damp;
                } else {
                    break;
                }
                damp *= 0.90;
            }
            mu.est_x = ex;
            mu.est_y = ey;
        }
    }

    Vec2 predict_enemy(const bot::Match& m, int s, double steps_ahead) const {
        const auto& mu = mem[s];
        double ex = mu.est_x, ey = mu.est_y;
        if (mu.mode == "STAGGER" && mu.stagger_t > mu.info_age + steps_ahead) return {ex, ey};
        if (mu.mode == "CAST_LOCK" && steps_ahead <= 4.0) return {ex, ey};
        double mult = 0.84;
        if (mu.mode == "GUARD") mult = 0.5;
        else if (mu.mode == "MELEE") mult = 0.4;
        else if (mu.info_age >= 5) mult = 0.45;
        int whole = static_cast<int>(std::ceil(steps_ahead));
        double rem = steps_ahead;
        for (int k = 0; k < whole && rem > 0.0; ++k) {
            double dt = std::min(1.0, rem);
            double dvx = mu.vx * mult * dt, dvy = mu.vy * mult * dt;
            if (point_safe(m, ex + dvx, ey + dvy, m.wave, 350.0)) {
                ex += dvx; ey += dvy;
            } else if (point_safe(m, ex + dvx, ey, m.wave, 350.0)) {
                ex += dvx;
            } else if (point_safe(m, ex, ey + dvy, m.wave, 350.0)) {
                ey += dvy;
            } else {
                break;
            }
            rem -= dt;
        }
        return {ex, ey};
    }

    Vec2 lead_aim(const bot::Match& m, int target_s, double proj_speed, int windup) const {
        const auto& me = m.units[m.seat];
        const auto& mu = mem[target_s];
        if (proj_speed <= 1.0) {
            return predict_enemy(m, target_s, static_cast<double>(windup));
        }
        Vec2 p = {mu.est_x, mu.est_y};
        for (int iter = 0; iter < 3; ++iter) {
            double d = std::hypot(p.x - me.x, p.y - me.y);
            double t_hit = std::min(14.0, windup + d / proj_speed);
            p = predict_enemy(m, target_s, t_hit);
        }
        return p;
    }

    struct ThreatInfo {
        bool incoming_soon = false;
        bool shieldable_soon = false;
        bool lethal_or_heavy = false;
        bool incoming_laser = false;
        bool enemy_rail_ready = false;
        bool incoming_melee = false;
        double worst_imp = 0.0;
        double worst_dmg = 0.0;
        double shield_imp = 0.0;
        double shield_dmg = 0.0;
        Vec2 threat_dir = {1.0, 0.0};
        Vec2 shield_dir = {1.0, 0.0};
    };

    ThreatInfo analyze_threats(const bot::Match& m) const {
        ThreatInfo ti;
        const auto& me = m.units[m.seat];
        int proj_lag = std::max(0, m.t - m.seen);

        for (const auto& p : m.entities) {
            if (p.owner == m.seat) continue;
            if (p.kind == "DRONE_POD" || p.kind == "PRISM_WALL" ||
                p.kind == "RETURN_BEACON" || p.kind == "RECON_BEACON") continue;

            double px = p.x + p.vx * proj_lag;
            double py = p.y + p.vy * proj_lag;
            double pvx = p.vx, pvy = p.vy;
            double hit_rad = MECH_R + p.r + 75.0;
            double imp = 12.0, dmg = 4.0;
            if (p.kind == "BAZOOKA") { hit_rad = MECH_R + 1550.0; imp = 42.0; dmg = 10.0; }
            else if (p.kind == "MISSILE") { hit_rad = MECH_R + p.r + 125.0; imp = 20.0; dmg = 6.0; }
            else if (p.kind == "SHOTGUN_PELLET") { imp = 10.0; dmg = 3.0; }
            else if (p.kind == "PROX_MINE") { hit_rad = MECH_R + 1450.0; imp = 38.0; dmg = 8.0; }
            else if (p.kind == "GRAV_WELL") { hit_rad = MECH_R + 2400.0; imp = 16.0; dmg = 2.0; }
            else if (p.kind == "REPLY_PULSE") { imp = 18.0; dmg = 6.0; }
            if (p.flags & 4) { imp += 18.0; if (p.kind == "BAZOOKA") hit_rad = MECH_R + 2300.0; }

            for (int k = 0; k <= 5; ++k) {
                double sx = me.x + me.vx * k * 0.85;
                double sy = me.y + me.vy * k * 0.85;
                double qx = px + pvx * k;
                double qy = py + pvy * k;
                double d = std::hypot(qx - sx, qy - sy);
                if (d < hit_rad) {
                    if (k <= 3) {
                        ti.incoming_soon = true;
                        ti.worst_imp += imp;
                        ti.worst_dmg += dmg;
                        if (imp >= 20.0 || p.kind == "BAZOOKA" || p.kind == "MISSILE") ti.lethal_or_heavy = true;
                        ti.threat_dir = unit({px - me.x, py - me.y});
                    }
                    if (k >= 2 && k <= 5) {
                        ti.shieldable_soon = true;
                        ti.shield_imp += imp;
                        ti.shield_dmg += dmg;
                        ti.shield_dir = unit({px - me.x, py - me.y});
                    }
                    break;
                }
            }
        }

        for (int s = 0; s < static_cast<int>(m.units.size()); ++s) {
            if (s == m.seat) continue;
            const auto& mu = mem[s];
            if (mu.alive != 1 || mu.info_age > 5) continue;
            Vec2 to_me = {me.x - mu.est_x, me.y - mu.est_y};
            double dist = norm(to_me);
            Vec2 enemy_aim = unit({mu.aimx, mu.aimy});
            double align = dist > 1.0 ? dot(enemy_aim, to_me) / dist : 1.0;

            if (enemy_has_rail[s] && dist < 14200.0 && has_los(m, mu.est_x, mu.est_y, me.x, me.y, true)) {
                if (mu.rech_cd <= 4 && mu.attn >= 34) ti.enemy_rail_ready = true;
                if (mu.mode == "CAST_LOCK" && align > 0.93) {
                    int eff_ph = mu.ph + mu.info_age;
                    if (eff_ph >= 1 && eff_ph <= 4) {
                        ti.incoming_laser = true;
                        ti.threat_dir = unit({mu.est_x - me.x, mu.est_y - me.y});
                    }
                }
            }
            if (mu.mode == "MELEE" && dist < 3300.0 && align > 0.65) {
                ti.incoming_melee = true;
                ti.threat_dir = unit({mu.est_x - me.x, mu.est_y - me.y});
            }
        }
        return ti;
    }

    double eval_qb_dir(const bot::Match& m, Vec2 dir, int fw, const ThreatInfo& ti, int target_s) const {
        const auto& me = m.units[m.seat];
        dir = unit(dir);
        double total_dist = has_assault_qb ? 3200.0 : 1100.0;
        int move_steps = has_assault_qb ? 4 : 2;
        double step_d = total_dist / move_steps;

        double cx = me.x, cy = me.y;
        for (int k = 1; k <= move_steps; ++k) {
            double nx = cx + dir.x * step_d;
            double ny = cy + dir.y * step_d;
            if (circle_hits_wall(m, nx, ny, 385.0)) {
                double lo = 0.0, hi = 1.0;
                for (int it = 0; it < 5; ++it) {
                    double mid = 0.5 * (lo + hi);
                    if (circle_hits_wall(m, cx + dir.x * step_d * mid, cy + dir.y * step_d * mid, 385.0)) hi = mid;
                    else lo = mid;
                }
                cx += dir.x * step_d * lo;
                cy += dir.y * step_d * lo;
                if (point_in_abyss(m, cx, cy, m.wave)) return -1e9;
                break;
            }
            cx = nx; cy = ny;
            bool can_cross_pit = has_assault_qb ? (k <= 3) : (k == 1);
            if (!can_cross_pit && point_in_abyss(m, cx, cy, m.wave)) return -1e9;
        }
        if (point_in_abyss(m, cx, cy, m.wave)) return -1e9;
        double ab_now = dist_to_abyss_mm(m, cx, cy, m.wave, 3);
        if (ab_now < 420.0) return -1e9;
        double ab_fut = dist_to_abyss_mm(m, cx, cy, fw, 3);

        double score = 0.0;
        if (point_in_abyss(m, cx, cy, fw)) score -= 800.0;
        score += std::min(ab_now, 1500.0) * 0.4;
        score += std::min(ab_fut, 1500.0) * 0.25;

        double parallel = std::abs(dot(dir, ti.threat_dir));
        if (ti.incoming_laser) score += (1.0 - parallel) * 1500.0;
        if (ti.incoming_melee) score -= dot(dir, ti.threat_dir) * 1250.0;

        int proj_lag = std::max(0, m.t - m.seen);
        for (const auto& p : m.entities) {
            if (p.owner == m.seat) continue;
            if (p.kind == "DRONE_POD" || p.kind == "PRISM_WALL" ||
                p.kind == "RETURN_BEACON" || p.kind == "RECON_BEACON") continue;
            double px = p.x + p.vx * (proj_lag + move_steps);
            double py = p.y + p.vy * (proj_lag + move_steps);
            double d = std::hypot(px - cx, py - cy);
            double safe_r = (p.kind == "BAZOOKA") ? 2000.0 : 900.0;
            if (d < safe_r) score -= (safe_r - d) * 1.2;
        }

        int c0 = static_cast<int>(me.x) / CELL, r0 = static_cast<int>(me.y) / CELL;
        int c1 = std::max(0, std::min(C - 1, static_cast<int>(cx) / CELL));
        int r1 = std::max(0, std::min(R - 1, static_cast<int>(cy) / CELL));
        if (in_grid(r0, c0) && safe_bfs[idx(r0, c0)] > 0) {
            score += (safe_bfs[idx(r0, c0)] - safe_bfs[idx(r1, c1)]) * 220.0;
        }
        if (target_s >= 0 && mem[target_s].ever_seen) {
            double d_old = std::hypot(mem[target_s].est_x - me.x, mem[target_s].est_y - me.y);
            double d_new = std::hypot(mem[target_s].est_x - cx, mem[target_s].est_y - cy);
            score += (std::abs(d_old - 6500.0) - std::abs(d_new - 6500.0)) * 0.08;
        }
        return score;
    }

    int select_primary_target(const bot::Match& m) const {
        const auto& me = m.units[m.seat];
        int best_s = -1;
        double best_score = -1e18;
        for (int s = 0; s < static_cast<int>(m.units.size()); ++s) {
            if (s == m.seat) continue;
            const auto& mu = mem[s];
            if (mu.alive == 0 || !mu.ever_seen) continue;
            double d = std::hypot(mu.est_x - me.x, mu.est_y - me.y);
            double sc = -d * 0.12;
            if (mu.fresh_visible) sc += 520.0;
            else sc -= mu.info_age * 25.0;
            if (has_los(m, me.x, me.y, mu.est_x, mu.est_y, true)) sc += 460.0;
            if (mu.stagger_t > mu.info_age + 2) sc += 920.0;
            if (is_ffa) {
                if (mu.ap <= 22) sc += 2500.0;
                else if (mu.ap <= 45) sc += 1350.0;
                else if (mu.ap <= 80) sc += 550.0;
                sc += (250 - mu.ap) * 4.5;
            }
            if (sc > best_score) {
                best_score = sc;
                best_s = s;
            }
        }
        return best_s;
    }

    Vec2 get_search_waypoint(const bot::Match& m, int target_s, int fw) const {
        const auto& me = m.units[m.seat];
        if (target_s >= 0 && mem[target_s].ever_seen && mem[target_s].info_age < 90) {
            double d = std::hypot(mem[target_s].est_x - me.x, mem[target_s].est_y - me.y);
            if (d > 2200.0 && !point_in_abyss(m, mem[target_s].est_x, mem[target_s].est_y, fw)) {
                return {mem[target_s].est_x, mem[target_s].est_y};
            }
        }
        int n = static_cast<int>(patrol_points.size());
        if (n == 0) return {core_cx, core_cy};
        int phase = (m.t / 80 + m.seat) % n;
        for (int tries = 0; tries < n; ++tries) {
            Vec2 pt = patrol_points[(phase + tries) % n];
            if (!point_in_abyss(m, pt.x, pt.y, fw) && std::hypot(pt.x - me.x, pt.y - me.y) > 2000.0) {
                return pt;
            }
        }
        return {core_cx, core_cy};
    }

    bool my_drone_alive(const bot::Match& m) const {
        for (const auto& e : m.entities) {
            if (e.owner == m.seat && e.kind == "DRONE_POD") return true;
        }
        return false;
    }

    Vec2 choose_move(const bot::Match& m, int target_s, bool searching, int fw, const ThreatInfo& ti) const {
        const auto& me = m.units[m.seat];
        int r0 = std::max(0, std::min(R - 1, me.y / CELL));
        int c0 = std::max(0, std::min(C - 1, me.x / CELL));
        bool in_collapse_danger = (collapse_wave[idx(r0, c0)] <= fw);
        bool need_vent = (me.attn < 52 && vent_bfs[idx(r0, c0)] <= 8);

        std::vector<Vec2> enemies_pos;
        for (int s = 0; s < static_cast<int>(m.units.size()); ++s) {
            if (s == m.seat) continue;
            if (mem[s].alive != 0 && mem[s].ever_seen && mem[s].info_age < 40) {
                enemies_pos.push_back({mem[s].est_x, mem[s].est_y});
            }
        }

        double desired_dist = 6600.0;
        if (!searching && target_s >= 0) {
            const auto& tmu = mem[target_s];
            if (tmu.stagger_t > tmu.info_age + 6 && me.melee_cd <= 4 && me.attn >= 30) {
                desired_dist = 1500.0;
            } else if (enemy_has_shotgun[target_s]) {
                desired_dist = 8200.0;
            } else if (is_ffa && enemies_pos.size() >= 2) {
                desired_dist = 8800.0;
            } else if (!is_ffa && m.t > 750 && me.ap > tmu.ap + 35) {
                desired_dist = 8500.0;
            } else if (me.rech_cd > 4 || me.attn < 36) {
                desired_dist = 9000.0;
            }
        }

        // Only compute explicit corner-unstick BFS guide when searching OR actually stuck on a pillar!
        Vec2 unstick_dir = {0.0, 0.0};
        if (searching || stuck_ticks >= 5) {
            unstick_dir = trace_bfs_step(m, in_collapse_danger ? safe_bfs : target_bfs, me.x, me.y);
        }

        Vec2 best_dir = {0.0, 0.0};
        double best_score = -1e18;
        int proj_lag = std::max(0, m.t - m.seen);
        double accel = is_heavy ? (max_speed / 3.0) : (is_light ? max_speed : (max_speed / 2.0));

        // Keep proven 4-step simulation horizon (1.1~1.3m) so narrow bridges retain full dodging mobility!
        for (int k = 0; k <= 16; ++k) {
            Vec2 dir = {0.0, 0.0};
            if (k < 16) {
                double ang = (2.0 * PI * k) / 16.0;
                dir = {std::cos(ang), std::sin(ang)};
            }
            double sim_x = me.x, sim_y = me.y;
            double svx = me.vx, svy = me.vy;
            bool hits_abyss = false;
            bool hits_wall = false;
            double min_proj_pen = 0.0;

            for (int step = 1; step <= 4; ++step) {
                double tvx = dir.x * max_speed;
                double tvy = dir.y * max_speed;
                double dvx = tvx - svx, dvy = tvy - svy;
                double dv = std::hypot(dvx, dvy);
                if (dv > accel) {
                    svx += dvx * (accel / dv);
                    svy += dvy * (accel / dv);
                } else {
                    svx = tvx; svy = tvy;
                }
                double nx = sim_x + svx;
                double ny = sim_y + svy;
                if (point_in_abyss(m, nx, ny, m.wave)) {
                    hits_abyss = true;
                    break;
                }
                if (circle_hits_wall(m, nx, ny, 385.0)) {
                    hits_wall = true;
                    if (!circle_hits_wall(m, sim_x + svx, sim_y, 385.0) && !point_in_abyss(m, sim_x + svx, sim_y, m.wave)) {
                        nx = sim_x + svx; ny = sim_y; svy = 0;
                    } else if (!circle_hits_wall(m, sim_x, sim_y + svy, 385.0) && !point_in_abyss(m, sim_x, sim_y + svy, m.wave)) {
                        nx = sim_x; ny = sim_y + svy; svx = 0;
                    } else {
                        nx = sim_x; ny = sim_y; svx = 0; svy = 0;
                    }
                }
                sim_x = nx; sim_y = ny;

                for (const auto& p : m.entities) {
                    if (p.owner == m.seat) continue;
                    if (p.kind == "DRONE_POD" || p.kind == "PRISM_WALL" ||
                        p.kind == "RETURN_BEACON" || p.kind == "RECON_BEACON") continue;
                    double px = p.x + p.vx * (proj_lag + step);
                    double py = p.y + p.vy * (proj_lag + step);
                    double d = std::hypot(px - sim_x, py - sim_y);
                    double danger_r = (p.kind == "BAZOOKA") ? 2350.0 :
                                      (p.kind == "PROX_MINE") ? 1950.0 :
                                      (p.kind == "GRAV_WELL") ? 2700.0 : 1050.0;
                    if (p.flags & 4) danger_r += 500.0;
                    if (d < danger_r) {
                        double weight = (p.kind == "BAZOOKA") ? 2.6 : (p.kind == "MISSILE" ? 1.85 : 1.3);
                        min_proj_pen += (danger_r - d) * weight;
                    }
                }
            }

            if (hits_abyss) continue;

            double score = -min_proj_pen;
            if (hits_wall) score -= 220.0;

            double ab_now = dist_to_abyss_mm(m, sim_x, sim_y, m.wave, 3);
            double ab_fut = dist_to_abyss_mm(m, sim_x, sim_y, fw, 3);
            if (ab_now < 550.0) score -= (550.0 - ab_now) * 8.0;
            else if (ab_now < 1100.0) score -= (1100.0 - ab_now) * 1.1;
            if (point_in_abyss(m, sim_x, sim_y, fw)) score -= 2500.0;
            else if (ab_fut < 900.0) score -= (900.0 - ab_fut) * 0.8;

            int nr = std::max(0, std::min(R - 1, static_cast<int>(sim_y) / CELL));
            int nc = std::max(0, std::min(C - 1, static_cast<int>(sim_x) / CELL));

            if (in_collapse_danger || m.t >= m.shrink_start - 60) {
                score += (safe_bfs[idx(r0, c0)] - safe_bfs[idx(nr, nc)]) * (in_collapse_danger ? 950.0 : 120.0);
            }
            double core_d = std::hypot(sim_x - core_cx, sim_y - core_cy);
            score -= core_d * (m.t >= m.shrink_start - 100 ? 0.08 : 0.015);

            if (need_vent) {
                score += (vent_bfs[idx(r0, c0)] - vent_bfs[idx(nr, nc)]) * 260.0;
                if (m.terrain[nr][nc] == '*') score += 350.0;
            } else if (m.terrain[nr][nc] == '*' && me.attn < 82) {
                score += 180.0;
            }

            if (ti.incoming_laser) {
                double par = std::abs(dot(dir, ti.threat_dir));
                score += (1.0 - par) * 1850.0;
            }

            // Corner-unstick / fog-search steering (active only when searching or stuck!)
            if (norm2(unstick_dir) > 0.1 && k < 16) {
                score += dot(dir, unstick_dir) * (stuck_ticks >= 5 ? 780.0 : 520.0);
            }

            if (searching) {
                score += (target_bfs[idx(r0, c0)] - target_bfs[idx(nr, nc)]) * 320.0;
                if (k == 16) score -= 450.0;
            } else if (target_s >= 0 && mem[target_s].ever_seen) {
                const auto& tmu = mem[target_s];
                double d_t = std::hypot(sim_x - tmu.est_x, sim_y - tmu.est_y);
                bool los_now = has_los(m, sim_x, sim_y, tmu.est_x, tmu.est_y, true);

                if (!los_now || d_t > desired_dist + 2200.0) {
                    score += (target_bfs[idx(r0, c0)] - target_bfs[idx(nr, nc)]) * 280.0;
                }
                score -= std::abs(d_t - desired_dist) * 0.14;

                Vec2 to_t = unit({tmu.est_x - me.x, tmu.est_y - me.y});
                double strafe = std::abs(dir.x * (-to_t.y) + dir.y * to_t.x);
                if (d_t < 11000.0 && k < 16) score += strafe * 225.0;

                bool weapons_ready = (me.rech_cd <= 2 && me.cast_cd <= 1 && me.attn >= 34);
                if (weapons_ready && los_now && d_t <= 13500.0) score += 265.0;
                else if (!weapons_ready && !los_now && d_t < 10000.0) score += 185.0;

                if (d_t < 8500.0) {
                    Vec2 away = unit({sim_x - tmu.est_x, sim_y - tmu.est_y});
                    double behind_x = sim_x + away.x * 1300.0;
                    double behind_y = sim_y + away.y * 1300.0;
                    if (point_in_abyss(m, behind_x, behind_y, m.wave)) {
                        score -= enemy_has_bazooka[target_s] ? 1100.0 : 500.0;
                    }
                }
            }

            if (is_ffa && enemies_pos.size() >= 2) {
                int close_cnt = 0;
                Vec2 sum_dir = {0, 0};
                for (const auto& ep : enemies_pos) {
                    double d = std::hypot(sim_x - ep.x, sim_y - ep.y);
                    if (d < 6500.0) {
                        ++close_cnt;
                        score -= (6500.0 - d) * 0.08;
                    }
                    sum_dir = sum_dir + unit({ep.x - sim_x, ep.y - sim_y});
                }
                if (close_cnt >= 2 && norm(sum_dir) < 0.8) score -= 660.0;
            }

            if (k < 16) {
                double vn = std::hypot(me.vx, me.vy);
                if (vn > 50.0) score += dot(dir, {me.vx / vn, me.vy / vn}) * 45.0;
            } else {
                score -= 65.0;
            }

            if (score > best_score) {
                best_score = score;
                best_dir = dir;
            }
        }
        return best_dir;
    }

    bot::Action decide(const bot::Match& m) {
        if (!initialized) init(m);
        const auto& me = m.units[m.seat];
        if (me.alive != 1) return {};

        if (m.t > 0) {
            if (me.mode == "FREE" && std::hypot(me.x - last_x, me.y - last_y) < 120.0) {
                stuck_ticks = std::min(stuck_ticks + 1, 30);
            } else {
                stuck_ticks = 0;
            }
            last_x = me.x; last_y = me.y;
        }

        int fw = next_collapse_wave_soon(m, 42);
        update_wave_fields(m, fw);
        update_memory(m);

        int target_s = select_primary_target(m);
        bool searching = (target_s < 0 || mem[target_s].info_age > 35);
        Vec2 search_wp = {core_cx, core_cy};
        if (searching) {
            search_wp = get_search_waypoint(m, target_s, fw);
            compute_target_bfs(m, search_wp.x, search_wp.y, fw);
        } else {
            compute_target_bfs(m, mem[target_s].est_x, mem[target_s].est_y, fw);
        }

        Vec2 default_aim = searching ? Vec2{search_wp.x - me.x, search_wp.y - me.y}
                                     : Vec2{mem[target_s].est_x - me.x, mem[target_s].est_y - me.y};

        ThreatInfo ti = analyze_threats(m);

        if (me.mode == "GUARD") {
            bool can_qb = (me.qb_cd == 0 || me.qb_chain_t > 0) && me.attn >= (has_assault_qb ? 26 : 18);
            if (can_qb && (ti.incoming_laser || ti.incoming_melee)) {
                Vec2 best_q = {0, 0};
                double best_qs = -1e8;
                for (int k = 0; k < 16; ++k) {
                    double ang = (2.0 * PI * k) / 16.0;
                    Vec2 d = {std::cos(ang), std::sin(ang)};
                    double sc = eval_qb_dir(m, d, fw, ti, target_s);
                    if (sc > best_qs) { best_qs = sc; best_q = d; }
                }
                if (best_qs > -1e7) {
                    return {0, 0, 3, clamp_dir(best_q.x * 10000), clamp_dir(best_q.y * 10000)};
                }
            }
            Vec2 mv = choose_move(m, target_s, searching, fw, ti);
            return {clamp_dir(mv.x * 10000), clamp_dir(mv.y * 10000), 0,
                    clamp_dir(default_aim.x), clamp_dir(default_aim.y)};
        }

        if (me.mode != "FREE") {
            Vec2 mv = choose_move(m, target_s, searching, fw, ti);
            return {clamp_dir(mv.x * 10000), clamp_dir(mv.y * 10000), 0,
                    clamp_dir(default_aim.x), clamp_dir(default_aim.y)};
        }

        Vec2 mv = choose_move(m, target_s, searching, fw, ti);
        int mx = clamp_dir(mv.x * 10000.0);
        int my = clamp_dir(mv.y * 10000.0);

        // --- PRIORITY 1: Emergency Abyss Rescue QB ---
        bool can_qb = (me.qb_cd == 0 || me.qb_chain_t > 0) && me.attn >= (has_assault_qb ? 26 : 18);
        double cur_ab = dist_to_abyss_mm(m, me.x, me.y, m.wave, 2);
        bool sliding_into_pit = point_in_abyss(m, me.x + me.vx * 2.0, me.y + me.vy * 2.0, m.wave) ||
                                point_in_abyss(m, me.x + me.vx * 1.0, me.y + me.vy * 1.0, m.wave);
        int r0 = std::max(0, std::min(R - 1, me.y / CELL));
        int c0 = std::max(0, std::min(C - 1, me.x / CELL));
        int next_collapse_t = m.shrink_start + (m.wave + 1) * m.shrink_every;
        bool collapse_imminent = (collapse_wave[idx(r0, c0)] == m.wave + 1 && next_collapse_t - m.t <= 10);

        if (can_qb && (sliding_into_pit || cur_ab < 260.0 || collapse_imminent)) {
            Vec2 best_q = {0, 0};
            double best_qs = -1e8;
            for (int k = 0; k < 16; ++k) {
                double ang = (2.0 * PI * k) / 16.0;
                Vec2 d = {std::cos(ang), std::sin(ang)};
                double sc = eval_qb_dir(m, d, fw, ti, target_s);
                if (sc > best_qs) { best_qs = sc; best_q = d; }
            }
            if (best_qs > -1e7) {
                return {mx, my, 3, clamp_dir(best_q.x * 10000), clamp_dir(best_q.y * 10000)};
            }
        }

        // --- PRIORITY 2A: Proven QB Dodge ---
        bool need_dodge_qb = ti.incoming_laser || ti.incoming_melee ||
                             (ti.incoming_soon && (ti.lethal_or_heavy || ti.worst_imp >= me.attn * 0.45));
        if (can_qb && need_dodge_qb) {
            Vec2 best_q = {0, 0};
            double best_qs = -1e8;
            for (int k = 0; k < 16; ++k) {
                double ang = (2.0 * PI * k) / 16.0;
                Vec2 d = {std::cos(ang), std::sin(ang)};
                double sc = eval_qb_dir(m, d, fw, ti, target_s);
                if (sc > best_qs) { best_qs = sc; best_q = d; }
            }
            if (best_qs > -500.0) {
                return {mx, my, 3, clamp_dir(best_q.x * 10000), clamp_dir(best_q.y * 10000)};
            }
        }

        // --- PRIORITY 2B: Anti-Rail Aware Shield (only when QB unavailable & no ready enemy RAIL_BEAM!) ---
        bool enemy_in_melee_threat = false;
        for (int s = 0; s < static_cast<int>(m.units.size()); ++s) {
            if (s == m.seat) continue;
            if (mem[s].alive == 1 && mem[s].info_age <= 5 &&
                std::hypot(mem[s].est_x - me.x, mem[s].est_y - me.y) < 3100.0) {
                enemy_in_melee_threat = true;
            }
        }
        if (ti.shieldable_soon && !ti.incoming_laser && !ti.incoming_melee && !enemy_in_melee_threat &&
            (!ti.enemy_rail_ready || has_buckler_ex) &&
            me.guard_cd == 0 && me.attn >= 22 &&
            (ti.shield_imp >= 20.0 || ti.shield_dmg >= 7.0 || ti.shield_imp >= me.attn * 0.45)) {
            return {mx, my, 4, clamp_dir(ti.shield_dir.x * 10000), clamp_dir(ti.shield_dir.y * 10000)};
        }

        // --- PRIORITY 3: Melee Punish ---
        if (target_s >= 0 && mem[target_s].ever_seen && mem[target_s].info_age <= 3 &&
            me.melee_cd == 0 && me.attn >= 26) {
            const auto& tmu = mem[target_s];
            Vec2 pred = predict_enemy(m, target_s, melee_windup * 0.7);
            double dist = std::hypot(pred.x - me.x, pred.y - me.y);
            Vec2 mdir = unit({pred.x - me.x, pred.y - me.y});
            bool lunge_safe = true;
            for (int st = 1; st <= 4; ++st) {
                double lx = me.x + mdir.x * (melee_lunge * st / 4.0);
                double ly = me.y + mdir.y * (melee_lunge * st / 4.0);
                if (point_in_abyss(m, lx, ly, m.wave)) { lunge_safe = false; break; }
            }
            double max_m_dist = melee_range - 180.0;
            bool should_melee = false;
            if (lunge_safe && dist <= max_m_dist && has_los(m, me.x, me.y, pred.x, pred.y, false)) {
                if (tmu.stagger_t > tmu.info_age + melee_windup) should_melee = true;
                else if (tmu.mode == "GUARD" && dist <= max_m_dist - 120.0) should_melee = true;
                else if (dist <= max_m_dist - 320.0 && me.attn >= 42 && !ti.incoming_soon) should_melee = true;
            }
            if (should_melee) {
                return {mx, my, 2, clamp_dir(mdir.x * 10000), clamp_dir(mdir.y * 10000)};
            }
        }

        // --- PRIORITY 4: Fire Control / Weapon Firing ---
        if (me.cast_cd == 0 && me.rech_cd == 0 && !groups.empty()) {
            bool drone_up = my_drone_alive(m);

            auto eval_group = [&](const FireGroup& g, int extra_attn) -> std::pair<double, Vec2> {
                int total_cost = g.attn + extra_attn;
                if (me.attn < total_cost + 10) return {-1e9, default_aim};

                if (g.root == "DRONE_POD") {
                    if (drone_up) return {-1e9, default_aim};
                    if (collapse_wave[idx(r0, c0)] <= fw) return {-1e9, default_aim};
                    if (me.attn < total_cost + 24) return {-1e9, default_aim};
                    if (target_s < 0 || !mem[target_s].ever_seen) return {-1e9, default_aim};
                    double d = std::hypot(mem[target_s].est_x - me.x, mem[target_s].est_y - me.y);
                    if (d > 12800.0) return {-1e9, default_aim};
                    double sc = 800.0 - extra_attn * 12.0;
                    if (is_ffa) sc += 280.0;
                    if (me.attn >= 80) sc += 150.0;
                    return {sc, default_aim};
                }

                if (target_s < 0 || !mem[target_s].ever_seen) return {-1e9, default_aim};
                const auto& tmu = mem[target_s];
                if (tmu.info_age > 10) return {-1e9, default_aim};

                Vec2 aim_pt = lead_aim(m, target_s, g.speed, g.windup);
                Vec2 aim_vec = {aim_pt.x - me.x, aim_pt.y - me.y};
                double d = norm(aim_vec);
                if (d > g.max_range - 180.0) return {-1e9, default_aim};

                if (g.windup > 0 && (ti.incoming_soon || ti.incoming_laser || ti.incoming_melee || collapse_imminent)) {
                    return {-1e9, default_aim};
                }

                bool los_aim = has_los(m, me.x, me.y, aim_pt.x, aim_pt.y, true);
                bool los_cur = has_los(m, me.x, me.y, tmu.est_x, tmu.est_y, true);
                if (g.hitscan) {
                    if (!los_aim) return {-1e9, default_aim};
                } else if (g.tracking) {
                    Vec2 u = unit(aim_vec);
                    if (!has_los(m, me.x, me.y, me.x + u.x * std::min(d, 1550.0), me.y + u.y * std::min(d, 1550.0), true))
                        return {-1e9, default_aim};
                    if (!los_cur && d > 9500.0) return {-1e9, default_aim};
                } else {
                    if (!los_aim && !los_cur) return {-1e9, default_aim};
                    if (!los_aim) { aim_pt = {tmu.est_x, tmu.est_y}; aim_vec = {aim_pt.x - me.x, aim_pt.y - me.y}; }
                }

                bool is_kill_shot = (tmu.ap <= g.dmg + 2);
                bool is_punish = (tmu.mode == "STAGGER" || tmu.mode == "CAST_LOCK" ||
                                  tmu.mode == "MELEE" || tmu.mode == "GUARD");
                if (me.attn - total_cost < 25 && !is_kill_shot && !is_punish) {
                    return {-1e9, default_aim};
                }

                double sc = g.dmg * 26.0 + g.imp * 6.0 - extra_attn * 14.0;

                if (g.root == "RAIL_BEAM") {
                    if (tmu.info_age > 4) return {-1e9, default_aim};
                    if (tmu.mode == "GUARD") sc += 660.0;
                    if (tmu.mode == "STAGGER" || tmu.mode == "CAST_LOCK" || tmu.mode == "MELEE") sc += 550.0;
                    if (tmu.qb_cd > 3) sc += 250.0;
                    if (enemy_is_heavy[target_s]) sc += 190.0;
                    double eff_imp = g.imp * (enemy_is_heavy[target_s] ? 0.85 : 1.15);
                    if (tmu.attn <= eff_imp + 4) sc += 440.0;
                    if (!enemy_is_heavy[target_s] && !is_punish && tmu.qb_cd == 0 && d > 9500.0) sc -= 320.0;
                    if (is_kill_shot) sc += 820.0;
                } else if (g.root == "MISSILE") {
                    sc += 350.0;
                    if (tmu.mode == "GUARD") sc -= (enemy_has_parry[target_s] ? 580.0 : 190.0);
                    if (!los_cur) sc -= 120.0;
                    if (d >= 3200.0 && d <= 12200.0) sc += 165.0;
                    if (is_kill_shot) sc += 500.0;
                } else if (g.root == "BAZOOKA") {
                    if (d > 10500.0 && !is_punish) return {-1e9, default_aim};
                    Vec2 kb_dir = unit(aim_vec);
                    bool pit_knock = point_in_abyss(m, aim_pt.x + kb_dir.x * 1500.0, aim_pt.y + kb_dir.y * 1500.0, m.wave) ||
                                     point_in_abyss(m, aim_pt.x + kb_dir.x * 900.0, aim_pt.y + kb_dir.y * 900.0, m.wave);
                    if (pit_knock) sc += 860.0;
                    if (d < 7500.0) sc += 260.0;
                    else sc -= (d - 7500.0) * 0.08;
                    if (is_punish) sc += 400.0;
                    if (tmu.mode == "GUARD") sc -= 150.0;
                    if (is_ffa) {
                        for (int os = 0; os < static_cast<int>(m.units.size()); ++os) {
                            if (os == m.seat || os == target_s) continue;
                            if (mem[os].alive == 1 && mem[os].ever_seen &&
                                std::hypot(mem[os].est_x - aim_pt.x, mem[os].est_y - aim_pt.y) < 2200.0) {
                                sc += 460.0;
                            }
                        }
                    }
                } else if (g.root == "SHOTGUN_PELLET") {
                    if (d > 5000.0) return {-1e9, default_aim};
                    sc += (5000.0 - d) * 0.14;
                } else if (g.root == "PULSE_RIFLE") {
                    if (d > 8600.0) return {-1e9, default_aim};
                    if (d <= 6200.0) sc += 180.0;
                }

                if (extra_attn == 0) sc += 75.0;
                return {sc, aim_vec};
            };

            if (has_fire_ctrl) {
                int best_act = 0;
                double best_sc = 245.0;
                Vec2 best_aim = default_aim;
                int avail_count = 0;
                int total_groups = static_cast<int>(groups.size());

                for (const auto& g : groups) {
                    if ((me.group_mask & (1 << g.slot)) == 0) continue;
                    ++avail_count;
                    int extra = (g.slot == me.pc) ? 0 : 4;
                    auto [sc, av] = eval_group(g, extra);
                    if (sc > best_sc) {
                        best_sc = sc;
                        best_act = 10 + g.slot;
                        best_aim = av;
                    }
                }
                if (best_act != 0) {
                    return {mx, my, best_act, clamp_dir(best_aim.x), clamp_dir(best_aim.y)};
                }
                if (avail_count > 0 && avail_count < total_groups) {
                    bool only_unusable = true;
                    for (const auto& g : groups) {
                        if ((me.group_mask & (1 << g.slot)) == 0) continue;
                        if (g.root == "DRONE_POD" && drone_up) continue;
                        only_unusable = false;
                        break;
                    }
                    if (only_unusable) {
                        return {mx, my, 5, clamp_dir(default_aim.x), clamp_dir(default_aim.y)};
                    }
                }
            } else {
                for (const auto& g : groups) {
                    if (g.slot == me.pc) {
                        auto [sc, av] = eval_group(g, 0);
                        if (sc > 245.0) return {mx, my, 1, clamp_dir(av.x), clamp_dir(av.y)};
                        break;
                    }
                }
            }
        }

        // --- PRIORITY 5: Gap-Closing QB to Punish Staggered Enemy ---
        if (can_qb && target_s >= 0 && mem[target_s].ever_seen && me.attn >= 76) {
            const auto& tmu = mem[target_s];
            double d = std::hypot(tmu.est_x - me.x, tmu.est_y - me.y);
            if (tmu.stagger_t > tmu.info_age + 9 && d > 2200.0 && d < 5200.0 && me.melee_cd <= 4) {
                Vec2 to_t = unit({tmu.est_x - me.x, tmu.est_y - me.y});
                if (eval_qb_dir(m, to_t, fw, ti, target_s) > 0.0) {
                    return {mx, my, 3, clamp_dir(to_t.x * 10000), clamp_dir(to_t.y * 10000)};
                }
            }
        }

        return {mx, my, 0, clamp_dir(default_aim.x), clamp_dir(default_aim.y)};
    }
};

} // namespace

int main() {
    Brain brain;
    return bot::run([&](const bot::Match& m) { return brain.decide(m); });
}
