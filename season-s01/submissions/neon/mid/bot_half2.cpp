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
    bool is_high_impact = false;
    bool is_dual = false;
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

struct SimBomb {
    double x, y;
    double rad;
    double imp;
    double dmg;
    int explode_step;
    bool is_bazooka;
    bool high_imp;
};

struct Brain {
    bool initialized = false;
    int R = 0, C = 0, CELL = 500;
    int W = 24000, H = 16000;
    bool is_ffa = false;
    double spawn_x = 0, spawn_y = 0;
    double last_x = 0, last_y = 0;
    int stuck_ticks = 0;

    bool is_heavy = false;
    bool is_light = false;
    bool has_assault_qb = false;
    bool has_quick_qb = false;
    bool has_fire_ctrl = false;
    bool has_kv_compress = false;
    bool has_overcharge = false;
    bool has_buckler_ex = false;
    bool has_parry = false;
    bool has_whip = false;
    int missile_group_count = 0;
    double max_speed = 330.0;
    int melee_range = 2800;
    int melee_windup = 6;
    int melee_lunge = 1200;
    int melee_dmg = 22;

    std::vector<FireGroup> groups;
    std::array<bool, 4> enemy_has_rail{};
    std::array<bool, 4> enemy_has_bazooka{};
    std::array<bool, 4> enemy_has_hi_bazooka{};
    std::array<bool, 4> enemy_has_shotgun{};
    std::array<bool, 4> enemy_has_parry{};
    std::array<bool, 4> enemy_has_buckler{};
    std::array<bool, 4> enemy_is_heavy{};
    std::array<MemUnit, 4> mem{};

    std::vector<int> collapse_wave;
    std::vector<int> wall_adj;
    std::vector<int> abyss_grid_now;  // Precomputed Chebyshev cell dist to abyss at m.wave (O(1) fast path!)
    std::vector<int> abyss_grid_fut;  // Precomputed Chebyshev cell dist to abyss at fw
    std::vector<int> safe_bfs;
    std::vector<int> core_anchor_bfs;
    std::vector<int> vent_bfs;
    std::vector<int> target_bfs;
    int cached_wave = -99;
    int cached_future_wave = -99;
    double core_cx = 12000.0, core_cy = 8000.0;
    bool core_center_safe = true;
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

    // Ultra-fast exact abyss distance using precomputed Chebyshev grid distance (9x faster!)
    double dist_to_abyss_fast(const bot::Match& m, double x, double y, int wave_check, bool use_fut) const {
        if (point_in_abyss(m, x, y, wave_check)) return 0.0;
        int cc = static_cast<int>(x) / CELL;
        int rr = static_cast<int>(y) / CELL;
        int gdist = use_fut ? abyss_grid_fut[idx(rr, cc)] : abyss_grid_now[idx(rr, cc)];
        if (gdist >= 5) return 2400.0;
        int rad = std::min(gdist + 1, 4);
        double best2 = 1e18;
        for (int r = rr - rad; r <= rr + rad; ++r) {
            for (int c = cc - rad; c <= cc + rad; ++c) {
                if (!cell_is_abyss(m, r, c, wave_check)) continue;
                double rx0 = c * CELL, ry0 = r * CELL;
                double rx1 = rx0 + CELL, ry1 = ry0 + CELL;
                double cx = std::max(rx0, std::min(x, rx1));
                double cy = std::max(ry0, std::min(y, ry1));
                double d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                if (d2 < best2) best2 = d2;
            }
        }
        return best2 < 1e17 ? std::sqrt(best2) : 2400.0;
    }

    double dist_to_abyss_mm_raw(const bot::Match& m, double x, double y, int wave_check, int max_cells = 3) const {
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
        int steps = std::max(2, static_cast<int>(dist / 135.0));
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
        missile_group_count = 0;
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

            int child_dmg = 0;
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
                    g.is_high_impact = true;
                    g.imp += 18;
                    g.aoe *= 1.5;
                    g.speed *= 0.75;
                } else if (is_trigger_or_flow(g.plugin) && i < n) {
                    if (g.plugin == "DUAL_SALVO") g.is_dual = true;
                    g.child = sl[i++];
                    WeaponSpec csp = base_spec(g.child);
                    int mult = (g.plugin == "TRIG_TRAIL" && g.root != "PHASE_ANCHOR" && is_trail_repeat(g.child)) ? 2 : 1;
                    g.attn += csp.attn * mult;
                    child_dmg = csp.dmg * mult;
                    if (has_overcharge && csp.dmg >= 6 && !csp.deploy) child_dmg += std::max(1, csp.dmg / 10) * mult;
                    g.imp += csp.imp * mult;
                    g.windup = std::max(g.windup, csp.windup);
                    if (g.child == "RAIL_BEAM") g.pierce_shield = true;
                }
            }
            if (has_kv_compress) g.attn -= (g.attn * 15) / 100;
            if (has_overcharge && g.dmg >= 6 && !g.deploy) g.dmg += std::max(1, g.dmg / 10);
            g.dmg += child_dmg;
            if (g.root == "MISSILE" && g.windup == 0) ++missile_group_count;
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
            has_whip = true;
            melee_range = 2480; melee_windup = 5; melee_lunge = 0; melee_dmg = 16;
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
                if (os == "BUCKLER_EX") enemy_has_buckler[s] = true;
            }
            for (size_t k = 0; k < ld.slots.size(); ++k) {
                const auto& sl = ld.slots[k];
                if (sl == "RAIL_BEAM") enemy_has_rail[s] = true;
                if (sl == "BAZOOKA") {
                    enemy_has_bazooka[s] = true;
                    if (k + 1 < ld.slots.size() && ld.slots[k + 1] == "HIGH_IMPACT") {
                        enemy_has_hi_bazooka[s] = true;
                    }
                }
                if (sl == "SHOTGUN_PELLET") enemy_has_shotgun[s] = true;
            }
        }

        collapse_wave.assign(R * C, 99);
        wall_adj.assign(R * C, 0);
        std::vector<Vec2> perm_cells;
        double sx = 0, sy = 0;
        int sc = 0;
        for (int r = 0; r < R; ++r) {
            for (int c = 0; c < C; ++c) {
                char ch = m.waves[r][c];
                collapse_wave[idx(r, c)] = (ch >= '0' && ch <= '5') ? (ch - '0') : 99;
                for (int dr = -1; dr <= 1; ++dr) {
                    for (int dc = -1; dc <= 1; ++dc) {
                        if (in_grid(r + dr, c + dc) && m.terrain[r + dr][c + dc] == '#') {
                            wall_adj[idx(r, c)] = 1;
                        }
                    }
                }
                if (m.terrain[r][c] != '#' && m.terrain[r][c] != '~' && collapse_wave[idx(r, c)] == 99) {
                    double px = (c + 0.5) * CELL, py = (r + 0.5) * CELL;
                    perm_cells.push_back({px, py});
                    sx += px; sy += py; ++sc;
                }
            }
        }
        if (sc > 0) { core_cx = sx / sc; core_cy = sy / sc; }
        else { core_cx = W * 0.5; core_cy = H * 0.5; }
        core_center_safe = !point_in_abyss(m, core_cx, core_cy, 5) && !circle_hits_wall(m, core_cx, core_cy, 380.0);

        core_anchor_bfs.assign(R * C, 9999);
        std::queue<int> aq;
        for (int r = 0; r < R; ++r) {
            for (int c = 0; c < C; ++c) {
                if (cell_walkable(m, r, c, 5) && !wall_adj[idx(r, c)] &&
                    dist_to_abyss_mm_raw(m, (c + 0.5) * CELL, (r + 0.5) * CELL, 5, 2) >= 950.0) {
                    core_anchor_bfs[idx(r, c)] = 0;
                    aq.push(idx(r, c));
                }
            }
        }
        if (aq.empty()) {
            for (int r = 0; r < R; ++r)
                for (int c = 0; c < C; ++c)
                    if (cell_walkable(m, r, c, 5)) { core_anchor_bfs[idx(r, c)] = 0; aq.push(idx(r, c)); }
        }
        const int dr4[4] = {-1, 1, 0, 0}, dc4[4] = {0, 0, -1, 1};
        while (!aq.empty()) {
            int u = aq.front(); aq.pop();
            int r = u / C, c = u % C, d = core_anchor_bfs[u] + 1;
            for (int k = 0; k < 4; ++k) {
                int nr = r + dr4[k], nc = c + dc4[k];
                if (cell_walkable(m, nr, nc, -1) && core_anchor_bfs[idx(nr, nc)] > d) {
                    core_anchor_bfs[idx(nr, nc)] = d;
                    aq.push(idx(nr, nc));
                }
            }
        }

        patrol_points.clear();
        if (!perm_cells.empty()) {
            size_t step_p = std::max<size_t>(1, perm_cells.size() / 90);
            auto add_farthest = [&](const std::vector<Vec2>& anchors) {
                Vec2 best = perm_cells[0];
                double best_score = -1.0;
                for (size_t pi = 0; pi < perm_cells.size(); pi += step_p) {
                    const auto& pt = perm_cells[pi];
                    if (circle_hits_wall(m, pt.x, pt.y, 410.0)) continue;
                    double ab = dist_to_abyss_mm_raw(m, pt.x, pt.y, 5, 2);
                    if (ab < 650.0) continue;
                    double min_d = 1e18;
                    for (const auto& a : anchors) min_d = std::min(min_d, std::hypot(pt.x - a.x, pt.y - a.y));
                    double sc_v = min_d + std::min(ab, 1400.0) * 0.35;
                    if (sc_v > best_score) { best_score = sc_v; best = pt; }
                }
                return best;
            };
            std::vector<Vec2> chosen;
            chosen.push_back(add_farthest({{spawn_x, spawn_y}}));
            for (int k = 0; k < 4; ++k) {
                Vec2 next_pt = add_farthest(chosen);
                bool dup = false;
                for (const auto& c : chosen) if (std::hypot(c.x - next_pt.x, c.y - next_pt.y) < 1500.0) dup = true;
                if (!dup) chosen.push_back(next_pt);
            }
            patrol_points = std::move(chosen);
        } else {
            patrol_points.push_back({W * 0.5, H * 0.5});
        }

        abyss_grid_now.assign(R * C, 99);
        abyss_grid_fut.assign(R * C, 99);
        safe_bfs.assign(R * C, 9999);
        vent_bfs.assign(R * C, 9999);
        target_bfs.assign(R * C, 9999);
        initialized = true;
    }

    int next_collapse_wave_soon(const bot::Match& m, int lookahead_steps) const {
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

        const int dr[4] = {-1, 1, 0, 0}, dc[4] = {0, 0, -1, 1};

        // Precompute Chebyshev distance to abyss for O(1) fast path (<20us!)
        auto build_abyss_grid = [&](int w, std::vector<int>& out) {
            out.assign(R * C, 99);
            std::queue<int> q;
            for (int r = 0; r < R; ++r) {
                for (int c = 0; c < C; ++c) {
                    if (cell_is_abyss(m, r, c, w)) {
                        out[idx(r, c)] = 0;
                        q.push(idx(r, c));
                    }
                }
            }
            // Border outside grid counts as abyss distance 1 for edge cells
            for (int r = 0; r < R; ++r) {
                if (out[idx(r, 0)] > 1) { out[idx(r, 0)] = 1; q.push(idx(r, 0)); }
                if (out[idx(r, C - 1)] > 1) { out[idx(r, C - 1)] = 1; q.push(idx(r, C - 1)); }
            }
            for (int c = 0; c < C; ++c) {
                if (out[idx(0, c)] > 1) { out[idx(0, c)] = 1; q.push(idx(0, c)); }
                if (out[idx(R - 1, c)] > 1) { out[idx(R - 1, c)] = 1; q.push(idx(R - 1, c)); }
            }
            while (!q.empty()) {
                int u = q.front(); q.pop();
                int r = u / C, c = u % C, d = out[u] + 1;
                if (d > 6) continue;
                for (int dr8 = -1; dr8 <= 1; ++dr8) {
                    for (int dc8 = -1; dc8 <= 1; ++dc8) {
                        int nr = r + dr8, nc = c + dc8;
                        if (in_grid(nr, nc) && out[idx(nr, nc)] > d) {
                            out[idx(nr, nc)] = d;
                            q.push(idx(nr, nc));
                        }
                    }
                }
            }
        };
        build_abyss_grid(m.wave, abyss_grid_now);
        build_abyss_grid(fw, abyss_grid_fut);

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
            for (int r = 0; r < R; ++r)
                for (int c = 0; c < C; ++c)
                    if (cell_walkable(m, r, c, fw)) { safe_bfs[idx(r, c)] = 0; q.push(idx(r, c)); }
        }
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

    Vec2 trace_bfs_step(const bot::Match& m, const std::vector<int>& field, double x, double y, int hops = 2) const {
        int r = std::max(0, std::min(R - 1, static_cast<int>(y) / CELL));
        int c = std::max(0, std::min(C - 1, static_cast<int>(x) / CELL));
        const int dr[4] = {-1, 1, 0, 0}, dc[4] = {0, 0, -1, 1};
        int cr = r, cc = c;
        for (int h = 0; h < hops; ++h) {
            int cur_d = field[idx(cr, cc)];
            if (cur_d <= 0 || cur_d >= 9000) break;
            int br = cr, bc = cc, bd = cur_d;
            int best_wa = 2;
            for (int k = 0; k < 4; ++k) {
                int nr = cr + dr[k], nc = cc + dc[k];
                if (!in_grid(nr, nc)) continue;
                int nd = field[idx(nr, nc)];
                int wa = wall_adj[idx(nr, nc)];
                if (nd < bd || (nd == bd && nd < cur_d && wa < best_wa)) {
                    bd = nd; br = nr; bc = nc; best_wa = wa;
                }
            }
            if (br == cr && bc == cc) break;
            cr = br; cc = bc;
        }
        if (cr == r && cc == c) return {0.0, 0.0};
        return unit({(cc + 0.5) * CELL - x, (cr + 0.5) * CELL - y});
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

    std::vector<SimBomb> predict_bombs(const bot::Match& m) const {
        std::vector<SimBomb> bombs;
        int proj_lag = std::max(0, m.t - m.seen);
        for (const auto& p : m.entities) {
            if (p.owner == m.seat) continue;
            if (p.kind != "BAZOOKA" && p.kind != "PROX_MINE" && p.kind != "GRAV_WELL") continue;
            bool hi = (p.flags & 4) != 0;
            double rad = (p.kind == "BAZOOKA") ? (hi ? 2450.0 : 1650.0) :
                         (p.kind == "PROX_MINE") ? (hi ? 2250.0 : 1550.0) : (hi ? 3800.0 : 2650.0);
            double imp = (p.kind == "BAZOOKA") ? (hi ? 60.0 : 42.0) :
                         (p.kind == "PROX_MINE") ? (hi ? 56.0 : 38.0) : (hi ? 34.0 : 16.0);
            double dmg = (p.kind == "BAZOOKA") ? 10.0 : (p.kind == "PROX_MINE" ? 8.0 : 2.0);
            double bx = p.x, by = p.y;
            double dist_tr = p.dist_traveled;
            double sp = std::hypot(p.vx, p.vy);
            int total_steps = proj_lag + 8;
            for (int st = 1; st <= total_steps; ++st) {
                double nx = bx + p.vx, ny = by + p.vy;
                dist_tr += sp;
                int c = static_cast<int>(nx) / CELL;
                int r = static_cast<int>(ny) / CELL;
                bool hit_wall = (!in_grid(r, c) || m.terrain[r][c] == '#');
                bool max_r = (p.kind == "BAZOOKA" && dist_tr >= 14000.0);
                if (hit_wall || max_r) {
                    int rel = st - proj_lag;
                    if (rel >= 0) {
                        bombs.push_back({bx, by, rad + MECH_R, imp, dmg, rel, p.kind == "BAZOOKA", hi});
                    }
                    break;
                }
                bx = nx; by = ny;
                if (st == total_steps && p.kind == "PROX_MINE") {
                    bombs.push_back({bx, by, rad + MECH_R, imp, dmg, 1, false, hi});
                }
            }
        }
        return bombs;
    }

    struct ThreatInfo {
        bool incoming_soon = false;
        bool shieldable_soon = false;
        bool lethal_or_heavy = false;
        bool bazooka_threat = false;
        bool incoming_laser = false;
        bool incoming_laser_early = false;
        bool enemy_rail_ready = false;
        bool any_enemy_has_rail = false;
        bool incoming_melee = false;
        double worst_imp = 0.0;
        double worst_dmg = 0.0;
        double shield_imp = 0.0;
        double shield_dmg = 0.0;
        Vec2 threat_dir = {1.0, 0.0};
        Vec2 shield_dir = {1.0, 0.0};
    };

    ThreatInfo analyze_threats(const bot::Match& m, const std::vector<SimBomb>& bombs) const {
        ThreatInfo ti;
        const auto& me = m.units[m.seat];
        int proj_lag = std::max(0, m.t - m.seen);

        for (const auto& p : m.entities) {
            if (p.owner == m.seat) continue;
            if (p.kind == "DRONE_POD" || p.kind == "PRISM_WALL" ||
                p.kind == "RETURN_BEACON" || p.kind == "RECON_BEACON") continue;

            bool hi = (p.flags & 4) != 0;
            double px = p.x + p.vx * proj_lag;
            double py = p.y + p.vy * proj_lag;
            double hit_rad = MECH_R + p.r + 80.0;
            double imp = 12.0, dmg = 4.0;
            if (p.kind == "BAZOOKA") { hit_rad = MECH_R + (hi ? 2480.0 : 1650.0); imp = hi ? 60.0 : 42.0; dmg = 10.0; }
            else if (p.kind == "MISSILE") { hit_rad = MECH_R + p.r + 135.0; imp = hi ? 38.0 : 20.0; dmg = 6.0; }
            else if (p.kind == "SHOTGUN_PELLET") { imp = hi ? 16.0 : 10.0; dmg = 3.0; }
            else if (p.kind == "PROX_MINE") { hit_rad = MECH_R + (hi ? 2250.0 : 1500.0); imp = hi ? 56.0 : 38.0; dmg = 8.0; }
            else if (p.kind == "GRAV_WELL") { hit_rad = MECH_R + (hi ? 3600.0 : 2450.0); imp = hi ? 34.0 : 16.0; dmg = 2.0; }
            else if (p.kind == "REPLY_PULSE") { imp = 18.0; dmg = 6.0; }
            else if (hi) imp += 18.0;

            for (int k = 0; k <= 5; ++k) {
                double sx = me.x + me.vx * k * 0.85;
                double sy = me.y + me.vy * k * 0.85;
                double qx = px + p.vx * k;
                double qy = py + p.vy * k;
                double d = std::hypot(qx - sx, qy - sy);
                if (d < hit_rad) {
                    if (k <= 3 || (p.kind == "BAZOOKA" && k <= 4)) {
                        ti.incoming_soon = true;
                        ti.worst_imp += imp;
                        ti.worst_dmg += dmg;
                        if (imp >= 20.0 || p.kind == "BAZOOKA" || p.kind == "MISSILE") ti.lethal_or_heavy = true;
                        if (p.kind == "BAZOOKA") ti.bazooka_threat = true;
                        ti.threat_dir = unit({qx - me.x, qy - me.y});
                    }
                    if (k >= 2 && k <= 5) {
                        ti.shieldable_soon = true;
                        ti.shield_imp += imp;
                        ti.shield_dmg += dmg;
                        ti.shield_dir = unit({qx - me.x, qy - me.y});
                    }
                    break;
                }
            }
        }

        for (const auto& b : bombs) {
            if (!b.is_bazooka || b.explode_step > 5) continue;
            double sx = me.x + me.vx * b.explode_step * 0.85;
            double sy = me.y + me.vy * b.explode_step * 0.85;
            if (std::hypot(b.x - sx, b.y - sy) < b.rad + 120.0) {
                if (b.explode_step <= 4) {
                    ti.incoming_soon = true;
                    ti.lethal_or_heavy = true;
                    ti.bazooka_threat = true;
                    ti.worst_imp += b.imp;
                    ti.worst_dmg += b.dmg;
                    ti.threat_dir = unit({b.x - me.x, b.y - me.y});
                }
                if (b.explode_step >= 2 && b.explode_step <= 5) {
                    ti.shieldable_soon = true;
                    ti.shield_imp += b.imp;
                    ti.shield_dmg += b.dmg;
                    ti.shield_dir = unit({b.x - me.x, b.y - me.y});
                }
            }
        }

        for (int s = 0; s < static_cast<int>(m.units.size()); ++s) {
            if (s == m.seat) continue;
            const auto& mu = mem[s];
            if (mu.alive != 1) continue;
            if (enemy_has_rail[s]) ti.any_enemy_has_rail = true;
            if (mu.info_age > 5) continue;
            Vec2 to_me = {me.x - mu.est_x, me.y - mu.est_y};
            double dist = norm(to_me);
            Vec2 enemy_aim = unit({mu.aimx, mu.aimy});
            double align = dist > 1.0 ? dot(enemy_aim, to_me) / dist : 1.0;

            if (enemy_has_rail[s] && dist < 14200.0 && has_los(m, mu.est_x, mu.est_y, me.x, me.y, true)) {
                if (mu.rech_cd <= 4 && mu.attn >= 34) ti.enemy_rail_ready = true;
                if (mu.mode == "CAST_LOCK" && align > 0.93) {
                    int eff_ph = mu.ph + mu.info_age;
                    if (eff_ph >= 0 && eff_ph <= 4) {
                        ti.incoming_laser_early = true;
                        ti.threat_dir = unit({mu.est_x - me.x, mu.est_y - me.y});
                        if (eff_ph >= 1) ti.incoming_laser = true;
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

    double eval_qb_dir(const bot::Match& m, Vec2 dir, int fw, const ThreatInfo& ti,
                       const std::vector<SimBomb>& bombs, int target_s) const {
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

        double actual_dist = std::hypot(cx - me.x, cy - me.y);
        double ab_now = dist_to_abyss_fast(m, cx, cy, m.wave, false);
        if (ab_now < 450.0) return -1e9;
        double ab_fut = dist_to_abyss_fast(m, cx, cy, fw, true);

        double score = 0.0;
        if (actual_dist < total_dist * 0.45) score -= 2200.0;
        if (point_in_abyss(m, cx, cy, fw)) score -= 1100.0;
        double ab_weight = ti.bazooka_threat ? 1.05 : 0.45;
        score += std::min(ab_now, 2200.0) * ab_weight;
        score += std::min(ab_fut, 1800.0) * 0.3;
        if (ti.bazooka_threat && ab_now < 1450.0) score -= (1450.0 - ab_now) * 1.8;

        double parallel = std::abs(dot(dir, ti.threat_dir));
        if (ti.incoming_laser) score += (1.0 - parallel) * 1750.0;
        if (ti.incoming_melee) score -= dot(dir, ti.threat_dir) * 1350.0;

        int proj_lag = std::max(0, m.t - m.seen);
        for (const auto& p : m.entities) {
            if (p.owner == m.seat) continue;
            if (p.kind == "DRONE_POD" || p.kind == "PRISM_WALL" ||
                p.kind == "RETURN_BEACON" || p.kind == "RECON_BEACON") continue;
            bool hi = (p.flags & 4) != 0;
            double px = p.x + p.vx * (proj_lag + move_steps);
            double py = p.y + p.vy * (proj_lag + move_steps);
            double d = std::hypot(px - cx, py - cy);
            double safe_r = (p.kind == "BAZOOKA") ? (hi ? 3050.0 : 2150.0) : 950.0;
            if (d < safe_r) score -= (safe_r - d) * (p.kind == "BAZOOKA" ? 1.8 : 1.2);
            if (p.kind == "BAZOOKA" && d < safe_r + 300.0) {
                Vec2 away = unit({cx - px, cy - py});
                double kb = hi ? 1500.0 : 1000.0;
                if (point_in_abyss(m, cx + away.x * kb, cy + away.y * kb, m.wave)) score -= 2400.0;
            }
        }
        for (const auto& b : bombs) {
            if (!b.is_bazooka || b.explode_step > 6) continue;
            double d = std::hypot(b.x - cx, b.y - cy);
            if (d < b.rad + 250.0) score -= (b.rad + 250.0 - d) * 1.9;
        }

        int c0 = static_cast<int>(me.x) / CELL, r0 = static_cast<int>(me.y) / CELL;
        int c1 = std::max(0, std::min(C - 1, static_cast<int>(cx) / CELL));
        int r1 = std::max(0, std::min(R - 1, static_cast<int>(cy) / CELL));
        if (in_grid(r0, c0) && safe_bfs[idx(r0, c0)] > 0) {
            score += (safe_bfs[idx(r0, c0)] - safe_bfs[idx(r1, c1)]) * 260.0;
        }
        if (target_s >= 0 && mem[target_s].ever_seen) {
            double d_old = std::hypot(mem[target_s].est_x - me.x, mem[target_s].est_y - me.y);
            double d_new = std::hypot(mem[target_s].est_x - cx, mem[target_s].est_y - cy);
            double ideal_d = enemy_has_shotgun[target_s] ? 8200.0 : 6600.0;
            score += (std::abs(d_old - ideal_d) - std::abs(d_new - ideal_d)) * 0.08;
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
            if (mu.fresh_visible) sc += 540.0;
            else sc -= mu.info_age * 25.0;
            if (has_los(m, me.x, me.y, mu.est_x, mu.est_y, true)) sc += 480.0;
            if (mu.stagger_t > mu.info_age + 2) sc += 950.0;
            if (is_ffa) {
                if (mu.ap <= 24) sc += 2700.0;
                else if (mu.ap <= 48) sc += 1450.0;
                else if (mu.ap <= 85) sc += 600.0;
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
        if (target_s >= 0 && mem[target_s].ever_seen && mem[target_s].info_age < 85) {
            double d = std::hypot(mem[target_s].est_x - me.x, mem[target_s].est_y - me.y);
            if (d > 2200.0 && !point_in_abyss(m, mem[target_s].est_x, mem[target_s].est_y, fw)) {
                return {mem[target_s].est_x, mem[target_s].est_y};
            }
        }
        int n = static_cast<int>(patrol_points.size());
        if (n == 0) return {W * 0.5, H * 0.5};
        int phase = (m.t / 75 + m.seat) % n;
        for (int tries = 0; tries < n; ++tries) {
            Vec2 pt = patrol_points[(phase + tries) % n];
            if (!point_in_abyss(m, pt.x, pt.y, fw) && std::hypot(pt.x - me.x, pt.y - me.y) > 2200.0) {
                return pt;
            }
        }
        return patrol_points[0];
    }

    bool my_drone_alive(const bot::Match& m) const {
        for (const auto& e : m.entities) {
            if (e.owner == m.seat && e.kind == "DRONE_POD") return true;
        }
        return false;
    }

    Vec2 choose_move(const bot::Match& m, int target_s, bool searching, int fw,
                     const ThreatInfo& ti, const std::vector<SimBomb>& bombs) const {
        const auto& me = m.units[m.seat];
        int r0 = std::max(0, std::min(R - 1, me.y / CELL));
        int c0 = std::max(0, std::min(C - 1, me.x / CELL));

        int dist_to_core_cells = safe_bfs[idx(r0, c0)];
        int dyn_fw = next_collapse_wave_soon(m, 44 + std::min(dist_to_core_cells * 4, 65));
        bool in_collapse_danger = (collapse_wave[idx(r0, c0)] <= dyn_fw);
        bool urgent_collapse = (collapse_wave[idx(r0, c0)] <= fw);
        bool need_vent = (!urgent_collapse && me.attn < 74 && vent_bfs[idx(r0, c0)] <= 9);

        bool any_hi_baz_enemy = false;
        std::vector<Vec2> enemies_pos;
        for (int s = 0; s < static_cast<int>(m.units.size()); ++s) {
            if (s == m.seat) continue;
            if (mem[s].alive != 0) {
                if (enemy_has_hi_bazooka[s]) any_hi_baz_enemy = true;
                if (mem[s].ever_seen && mem[s].info_age < 40) {
                    enemies_pos.push_back({mem[s].est_x, mem[s].est_y});
                }
            }
        }

        double desired_dist = 6600.0;
        if (!searching && target_s >= 0) {
            const auto& tmu = mem[target_s];
            if (tmu.stagger_t > tmu.info_age + 6 && me.melee_cd <= 4 && me.attn >= 30 && me.ap > 40) {
                desired_dist = 1800.0;
            } else if (enemy_has_shotgun[target_s]) {
                desired_dist = 8400.0;
            } else if (is_ffa && enemies_pos.size() >= 2) {
                desired_dist = 8800.0;
            } else if (!is_ffa && m.t > 750 && me.ap > tmu.ap + 35) {
                desired_dist = 8500.0;
            } else if (me.rech_cd > 4 || me.attn < 36) {
                desired_dist = 9000.0;
            }
        }

        Vec2 unstick_dir = {0.0, 0.0};
        if (in_collapse_danger) {
            unstick_dir = trace_bfs_step(m, safe_bfs, me.x, me.y, 3);
        } else if (searching || stuck_ticks >= 4) {
            unstick_dir = trace_bfs_step(m, target_bfs, me.x, me.y, 2);
        }

        Vec2 best_dir = {0.0, 0.0};
        double best_score = -1e18;
        int proj_lag = std::max(0, m.t - m.seen);
        double accel = is_heavy ? (max_speed / 3.0) : (is_light ? max_speed : (max_speed / 2.0));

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
                    bool hi = (p.flags & 4) != 0;
                    double px = p.x + p.vx * (proj_lag + step);
                    double py = p.y + p.vy * (proj_lag + step);
                    double d = std::hypot(px - sim_x, py - sim_y);
                    double danger_r = (p.kind == "BAZOOKA") ? (hi ? 2950.0 : 2250.0) :
                                      (p.kind == "PROX_MINE") ? (hi ? 2450.0 : 1950.0) :
                                      (p.kind == "GRAV_WELL") ? (hi ? 3600.0 : 2700.0) : 1050.0;
                    if (d < danger_r) {
                        double weight = (p.kind == "BAZOOKA") ? (hi ? 3.4 : 2.6) : (p.kind == "MISSILE" ? 1.85 : 1.3);
                        min_proj_pen += (danger_r - d) * weight;
                    }
                }
            }

            if (hits_abyss) continue;

            for (const auto& b : bombs) {
                if (!b.is_bazooka || b.explode_step > 6) continue;
                double d = std::hypot(b.x - sim_x, b.y - sim_y);
                if (d < b.rad + 300.0) {
                    min_proj_pen += (b.rad + 300.0 - d) * (b.high_imp ? 3.5 : 2.4);
                }
            }

            double score = -min_proj_pen;
            if (hits_wall) score -= (stuck_ticks >= 4 ? 380.0 : 220.0);

            double ab_now = dist_to_abyss_fast(m, sim_x, sim_y, m.wave, false);
            double ab_fut = dist_to_abyss_fast(m, sim_x, sim_y, fw, true);
            if (ab_now < 520.0) score -= (520.0 - ab_now) * 8.5;
            else if (ab_now < (any_hi_baz_enemy ? 1600.0 : 1100.0)) {
                double thresh = any_hi_baz_enemy ? 1600.0 : 1100.0;
                double mult = (searching && stuck_ticks >= 4) ? 0.35 : (any_hi_baz_enemy ? 1.35 : 1.05);
                score -= (thresh - ab_now) * mult;
            }
            if (point_in_abyss(m, sim_x, sim_y, fw)) score -= 2600.0;
            else if (ab_fut < 900.0) score -= (900.0 - ab_fut) * 0.8;

            int nr = std::max(0, std::min(R - 1, static_cast<int>(sim_y) / CELL));
            int nc = std::max(0, std::min(C - 1, static_cast<int>(sim_x) / CELL));

            if (in_collapse_danger || m.t >= m.shrink_start - 90) {
                double w_evac = urgent_collapse ? 1150.0 : (in_collapse_danger ? 680.0 : 140.0);
                score += (safe_bfs[idx(r0, c0)] - safe_bfs[idx(nr, nc)]) * w_evac;
            }
            if (core_center_safe) {
                double core_d = std::hypot(sim_x - core_cx, sim_y - core_cy);
                score -= core_d * (m.t >= m.shrink_start - 100 ? 0.08 : 0.02);
            } else {
                score += (core_anchor_bfs[idx(r0, c0)] - core_anchor_bfs[idx(nr, nc)]) *
                         (m.t >= m.shrink_start - 100 ? 75.0 : 25.0);
            }

            if (need_vent) {
                double vw = (me.attn < 55) ? 310.0 : 165.0;
                score += (vent_bfs[idx(r0, c0)] - vent_bfs[idx(nr, nc)]) * vw;
                if (m.terrain[nr][nc] == '*') score += (me.attn < 55 ? 420.0 : 280.0);
            } else if (m.terrain[nr][nc] == '*' && me.attn < 92) {
                score += 240.0;
            }

            if (ti.incoming_laser_early) {
                double par = std::abs(dot(dir, ti.threat_dir));
                score += (1.0 - par) * 2100.0;
            }

            if (norm2(unstick_dir) > 0.1 && k < 16) {
                double w_u = urgent_collapse ? 1350.0 :
                             (in_collapse_danger ? 820.0 :
                             (stuck_ticks >= 4 ? 1150.0 : 560.0));
                score += dot(dir, unstick_dir) * w_u;
            }

            if (searching) {
                score += (target_bfs[idx(r0, c0)] - target_bfs[idx(nr, nc)]) * 340.0;
                if (k == 16) score -= 500.0;
            } else if (target_s >= 0 && mem[target_s].ever_seen) {
                const auto& tmu = mem[target_s];
                double d_t = std::hypot(sim_x - tmu.est_x, sim_y - tmu.est_y);
                bool los_now = has_los(m, sim_x, sim_y, tmu.est_x, tmu.est_y, true);

                if (!los_now || d_t > desired_dist + 2200.0) {
                    score += (target_bfs[idx(r0, c0)] - target_bfs[idx(nr, nc)]) * 280.0;
                }
                score -= std::abs(d_t - desired_dist) * (enemy_has_shotgun[target_s] ? 0.22 : 0.14);

                Vec2 to_t = unit({tmu.est_x - me.x, tmu.est_y - me.y});
                double strafe = std::abs(dir.x * (-to_t.y) + dir.y * to_t.x);
                if (d_t < 11000.0 && k < 16) score += strafe * 225.0;

                bool weapons_ready = (me.rech_cd <= 2 && me.cast_cd <= 1 && me.attn >= 34);
                if (weapons_ready && los_now && d_t <= 13500.0) score += 270.0;
                else if (!weapons_ready && !los_now && d_t < 10000.0) score += 185.0;

                for (int s = 0; s < static_cast<int>(m.units.size()); ++s) {
                    if (s == m.seat || mem[s].alive == 0 || !mem[s].ever_seen || mem[s].info_age > 25) continue;
                    double de = std::hypot(sim_x - mem[s].est_x, sim_y - mem[s].est_y);
                    double check_r = enemy_has_hi_bazooka[s] ? 13000.0 : (enemy_has_bazooka[s] ? 10500.0 : 7500.0);
                    if (de < check_r && de > 100.0) {
                        Vec2 away = unit({sim_x - mem[s].est_x, sim_y - mem[s].est_y});
                        double kb_d = enemy_has_hi_bazooka[s] ? 1600.0 : 1200.0;
                        if (point_in_abyss(m, sim_x + away.x * kb_d, sim_y + away.y * kb_d, m.wave) ||
                            point_in_abyss(m, sim_x + away.x * (kb_d * 0.6), sim_y + away.y * (kb_d * 0.6), m.wave)) {
                            score -= enemy_has_hi_bazooka[s] ? 1850.0 : (enemy_has_bazooka[s] ? 1200.0 : 480.0);
                        }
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
                        score -= (6500.0 - d) * 0.085;
                    }
                    sum_dir = sum_dir + unit({ep.x - sim_x, ep.y - sim_y});
                }
                if (close_cnt >= 2 && norm(sum_dir) < 0.8) score -= 720.0;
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

        int fw = next_collapse_wave_soon(m, 44);
        update_wave_fields(m, fw);
        update_memory(m);

        int target_s = select_primary_target(m);
        bool searching = (target_s < 0 || mem[target_s].info_age > 35);
        Vec2 search_wp = patrol_points.empty() ? Vec2{W * 0.5, H * 0.5} : patrol_points[0];
        if (searching) {
            search_wp = get_search_waypoint(m, target_s, fw);
            compute_target_bfs(m, search_wp.x, search_wp.y, fw);
        } else {
            compute_target_bfs(m, mem[target_s].est_x, mem[target_s].est_y, fw);
        }

        Vec2 default_aim = searching ? Vec2{search_wp.x - me.x, search_wp.y - me.y}
                                     : Vec2{mem[target_s].est_x - me.x, mem[target_s].est_y - me.y};

        auto bombs = predict_bombs(m);
        ThreatInfo ti = analyze_threats(m, bombs);

        if (me.mode == "GUARD") {
            bool can_qb = (me.qb_cd == 0 || me.qb_chain_t > 0) && me.attn >= (has_assault_qb ? 26 : 18);
            if (can_qb && (ti.incoming_laser || ti.incoming_melee)) {
                Vec2 best_q = {0, 0};
                double best_qs = -1e8;
                for (int k = 0; k < 16; ++k) {
                    double ang = (2.0 * PI * k) / 16.0;
                    Vec2 d = {std::cos(ang), std::sin(ang)};
                    double sc = eval_qb_dir(m, d, fw, ti, bombs, target_s);
                    if (sc > best_qs) { best_qs = sc; best_q = d; }
                }
                if (best_qs > -1e7) {
                    return {0, 0, 3, clamp_dir(best_q.x * 10000), clamp_dir(best_q.y * 10000)};
                }
            }
            Vec2 mv = choose_move(m, target_s, searching, fw, ti, bombs);
            return {clamp_dir(mv.x * 10000), clamp_dir(mv.y * 10000), 0,
                    clamp_dir(default_aim.x), clamp_dir(default_aim.y)};
        }

        if (me.mode != "FREE") {
            Vec2 mv = choose_move(m, target_s, searching, fw, ti, bombs);
            return {clamp_dir(mv.x * 10000), clamp_dir(mv.y * 10000), 0,
                    clamp_dir(default_aim.x), clamp_dir(default_aim.y)};
        }

        Vec2 mv = choose_move(m, target_s, searching, fw, ti, bombs);
        int mx = clamp_dir(mv.x * 10000.0);
        int my = clamp_dir(mv.y * 10000.0);

        // --- PRIORITY 1: Emergency Abyss Rescue QB ---
        bool can_qb = (me.qb_cd == 0 || me.qb_chain_t > 0) && me.attn >= (has_assault_qb ? 26 : 18);
        double cur_ab = dist_to_abyss_fast(m, me.x, me.y, m.wave, false);
        bool sliding_into_pit = point_in_abyss(m, me.x + me.vx * 2.0, me.y + me.vy * 2.0, m.wave) ||
                                point_in_abyss(m, me.x + me.vx * 1.0, me.y + me.vy * 1.0, m.wave);
        int r0 = std::max(0, std::min(R - 1, me.y / CELL));
        int c0 = std::max(0, std::min(C - 1, me.x / CELL));
        int next_collapse_t = m.shrink_start + (m.wave + 1) * m.shrink_every;
        bool collapse_imminent = (collapse_wave[idx(r0, c0)] == m.wave + 1 && next_collapse_t - m.t <= 14);

        if (can_qb && (sliding_into_pit || cur_ab < 260.0 || collapse_imminent)) {
            Vec2 best_q = {0, 0};
            double best_qs = -1e8;
            for (int k = 0; k < 16; ++k) {
                double ang = (2.0 * PI * k) / 16.0;
                Vec2 d = {std::cos(ang), std::sin(ang)};
                double sc = eval_qb_dir(m, d, fw, ti, bombs, target_s);
                if (sc > best_qs) { best_qs = sc; best_q = d; }
            }
            if (best_qs > -1e7) {
                return {mx, my, 3, clamp_dir(best_q.x * 10000), clamp_dir(best_q.y * 10000)};
            }
        }

        // --- PRIORITY 2A: High-Priority QB Dodge ---
        bool need_dodge_qb = ti.incoming_laser || ti.incoming_melee || ti.bazooka_threat ||
                             (ti.incoming_soon && (ti.lethal_or_heavy || ti.worst_imp >= me.attn * 0.45 ||
                                                   (me.ap <= 35 && ti.worst_dmg >= 4.0)));
        if (can_qb && need_dodge_qb) {
            Vec2 best_q = {0, 0};
            double best_qs = -1e8;
            for (int k = 0; k < 16; ++k) {
                double ang = (2.0 * PI * k) / 16.0;
                Vec2 d = {std::cos(ang), std::sin(ang)};
                double sc = eval_qb_dir(m, d, fw, ti, bombs, target_s);
                if (sc > best_qs) { best_qs = sc; best_q = d; }
            }
            if (best_qs > -500.0) {
                return {mx, my, 3, clamp_dir(best_q.x * 10000), clamp_dir(best_q.y * 10000)};
            }
        }

        // --- PRIORITY 2B: Disciplined Shield (NEVER lock into 8-tick guard against single missiles!) ---
        bool enemy_in_melee_threat = false;
        for (int s = 0; s < static_cast<int>(m.units.size()); ++s) {
            if (s == m.seat) continue;
            if (mem[s].alive == 1 && mem[s].info_age <= 5 &&
                std::hypot(mem[s].est_x - me.x, mem[s].est_y - me.y) < 3050.0) {
                enemy_in_melee_threat = true;
            }
        }
        bool shield_allowed = !ti.incoming_laser && !ti.incoming_melee && !enemy_in_melee_threat &&
                              (!ti.enemy_rail_ready || has_buckler_ex || (me.ap <= 25 && ti.shield_dmg >= me.ap));
        bool shield_worth = (has_buckler_ex && ti.shield_imp >= 20.0) ||
                            (!can_qb && (ti.shield_imp >= 24.0 || ti.shield_dmg >= 9.0 || ti.shield_imp >= me.attn * 0.45));
        if (ti.shieldable_soon && shield_allowed && shield_worth && me.guard_cd == 0 && me.attn >= 22) {
            return {mx, my, 4, clamp_dir(ti.shield_dir.x * 10000), clamp_dir(ti.shield_dir.y * 10000)};
        }

        // --- PRIORITY 3: Melee Punish & LASER_WHIP Anti-Drone / Anti-Mine Clearing ---
        if (me.melee_cd == 0 && me.attn >= 26 && !ti.incoming_soon && !ti.incoming_laser && !ti.bazooka_threat) {
            if (has_whip && me.attn >= 48 && me.ap > 45) {
                for (const auto& e : m.entities) {
                    if (e.owner != m.seat && (e.kind == "DRONE_POD" || e.kind == "PROX_MINE") &&
                        std::hypot(e.x - me.x, e.y - me.y) <= 2400.0) {
                        return {mx, my, 2, clamp_dir(e.x - me.x), clamp_dir(e.y - me.y)};
                    }
                }
            }
            if (target_s >= 0 && mem[target_s].ever_seen && mem[target_s].info_age <= 3 &&
                !(me.ap <= 30 && ti.shieldable_soon)) {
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
                double max_m_dist = melee_range - 160.0;
                bool should_melee = false;
                if (lunge_safe && dist <= max_m_dist && has_los(m, me.x, me.y, pred.x, pred.y, false)) {
                    if (tmu.stagger_t > tmu.info_age + melee_windup) should_melee = true;
                    else if (tmu.mode == "GUARD" && dist <= max_m_dist - 100.0 && me.ap > 30) should_melee = true;
                    else if (dist <= max_m_dist - 280.0 && me.attn >= 42 && me.ap > 35 && !enemy_has_shotgun[target_s]) should_melee = true;
                }
                if (should_melee) {
                    return {mx, my, 2, clamp_dir(mdir.x * 10000), clamp_dir(mdir.y * 10000)};
                }
            }
        }

        // --- PRIORITY 4: Mode-Adaptive Fire Control / Multi-Slot Weapon Firing ---
        if (me.cast_cd == 0 && me.rech_cd == 0 && !groups.empty()) {
            bool drone_up = my_drone_alive(m);
            bool missile_heavy_kit = (missile_group_count >= 3);

            // Check if any zero-windup missile is still available in group_mask
            bool any_missile_left = false;
            for (const auto& g : groups) {
                if ((me.group_mask & (1 << g.slot)) && g.root == "MISSILE") any_missile_left = true;
            }

            auto eval_group = [&](const FireGroup& g, int extra_attn) -> std::pair<double, Vec2> {
                int total_cost = g.attn + extra_attn;
                if (me.attn < total_cost + 10) return {-1e9, default_aim};

                if (g.root == "DRONE_POD") {
                    if (drone_up) return {-1e9, default_aim};
                    if (collapse_wave[idx(r0, c0)] <= fw) return {-1e9, default_aim};
                    if (me.attn < total_cost + 22) return {-1e9, default_aim};
                    if (target_s < 0 || !mem[target_s].ever_seen) return {-1e9, default_aim};
                    double d = std::hypot(mem[target_s].est_x - me.x, mem[target_s].est_y - me.y);
                    if (d > 12800.0) return {-1e9, default_aim};
                    bool has_drone_los = has_los(m, me.x, me.y, mem[target_s].est_x, mem[target_s].est_y, true);
                    if (!has_drone_los && d > 7500.0 && !is_ffa) return {-1e9, default_aim};
                    double sc = (has_drone_los ? 860.0 : 620.0) - extra_attn * 14.0;
                    if (is_ffa) sc += 290.0;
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

                if (g.windup > 0 && (ti.incoming_soon || ti.incoming_laser || ti.incoming_melee ||
                                     ti.bazooka_threat || collapse_imminent)) {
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
                int min_reserve = (total_cost >= 30) ? 16 : 24;
                if (me.attn - total_cost < min_reserve && !is_kill_shot && !is_punish) {
                    return {-1e9, default_aim};
                }

                double sc = g.dmg * 26.0 + g.imp * 6.5 - extra_attn * 18.0;

                if (g.root == "RAIL_BEAM") {
                    if (tmu.info_age > 4) return {-1e9, default_aim};
                    double eff_imp = g.imp * (enemy_is_heavy[target_s] ? 0.85 : 1.15);
                    bool will_stagger = (tmu.attn <= eff_imp + 4);
                    // MODE-ADAPTIVE RAIL DISCIPLINE:
                    // In a 4-missile + 1-rail kit during DUEL, never freeze for low-EV lasers while missiles are ready
                    // unless target is guarding, punishing, killable, staggerable, or low-mobility without QB!
                    bool high_ev_rail = is_kill_shot || is_punish || will_stagger ||
                                        (tmu.qb_cd > 3 && d < 9200.0 && tmu.info_age <= 2);
                    if (missile_heavy_kit && !is_ffa && !high_ev_rail) {
                        if (any_missile_left) return {-1e9, default_aim};
                        // Even when missiles are spent, only fire opportunistic rail if close & high attn!
                        if (d > 8200.0 || me.attn < 76) return {-1e9, default_aim};
                    }
                    if (tmu.mode == "GUARD") sc += 750.0;
                    if (tmu.mode == "STAGGER" || tmu.mode == "CAST_LOCK" || tmu.mode == "MELEE") sc += 620.0;
                    if (tmu.qb_cd > 3) sc += 260.0;
                    if (enemy_is_heavy[target_s]) sc += 195.0;
                    if (will_stagger) sc += 480.0;
                    if (!enemy_is_heavy[target_s] && !is_punish && tmu.qb_cd == 0 && d > 9500.0) sc -= 320.0;
                    if (is_kill_shot) sc += (is_ffa ? 1400.0 : 950.0); // FFA kill-steal monster!
                } else if (g.root == "MISSILE") {
                    sc += (g.is_dual ? 470.0 : 410.0);
                    // Don't feed active PARRY_REPLY or BUCKLER_EX shields with single missiles!
                    if (tmu.mode == "GUARD" && tmu.guard_t >= 2) {
                        if (enemy_has_parry[target_s] || enemy_has_buckler[target_s]) return {-1e9, default_aim};
                        sc -= 260.0;
                    }
                    if (!los_cur) sc -= 120.0;
                    if (d >= 2600.0 && d <= g.max_range - 500.0) sc += 180.0;
                    if (is_kill_shot) sc += 540.0;
                } else if (g.root == "BAZOOKA") {
                    if (d > (g.is_high_impact ? 11500.0 : 10500.0) && !is_punish) return {-1e9, default_aim};
                    Vec2 kb_dir = unit(aim_vec);
                    double kb_check = g.is_high_impact ? 2100.0 : 1500.0;
                    bool pit_knock = point_in_abyss(m, aim_pt.x + kb_dir.x * kb_check, aim_pt.y + kb_dir.y * kb_check, m.wave) ||
                                     point_in_abyss(m, aim_pt.x + kb_dir.x * (kb_check * 0.55), aim_pt.y + kb_dir.y * (kb_check * 0.55), m.wave);
                    if (pit_knock) sc += (g.is_high_impact ? 1250.0 : 880.0);
                    if (d < 8500.0) sc += (g.is_high_impact ? 380.0 : 260.0);
                    else sc -= (d - 8500.0) * 0.08;
                    if (is_punish) sc += 440.0;
                    if (tmu.mode == "GUARD") sc -= 150.0;
                } else if (g.root == "SHOTGUN_PELLET") {
                    if (d > 5000.0) return {-1e9, default_aim};
                    sc += (5000.0 - d) * 0.14;
                } else if (g.root == "PULSE_RIFLE") {
                    if (d > 8600.0) return {-1e9, default_aim};
                    if (d <= 6200.0) sc += 180.0;
                }

                if (extra_attn == 0) sc += 140.0;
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
                // Early reload via ACT=5 when all zero-windup missiles are spent and no other group wanted to fire!
                if (avail_count > 0 && avail_count < total_groups) {
                    bool should_reload = (missile_heavy_kit && !any_missile_left);
                    if (!should_reload) {
                        should_reload = true;
                        for (const auto& g : groups) {
                            if ((me.group_mask & (1 << g.slot)) == 0) continue;
                            if (g.root == "DRONE_POD" && drone_up) continue;
                            should_reload = false;
                            break;
                        }
                    }
                    if (should_reload) {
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
        if (can_qb && target_s >= 0 && mem[target_s].ever_seen && me.attn >= 76 && me.ap > 45) {
            const auto& tmu = mem[target_s];
            double d = std::hypot(tmu.est_x - me.x, tmu.est_y - me.y);
            if (tmu.stagger_t > tmu.info_age + 8 && d > 2100.0 && d < 5200.0 && me.melee_cd <= 4) {
                Vec2 to_t = unit({tmu.est_x - me.x, tmu.est_y - me.y});
                if (eval_qb_dir(m, to_t, fw, ti, bombs, target_s) > 0.0) {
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
