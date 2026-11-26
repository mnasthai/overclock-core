#include "m1_bot.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <string>
#include <vector>

namespace {

constexpr int INF = 1000000000;
constexpr double PI = 3.14159265358979323846;

struct WeaponSpec {
    int base_attn = 6;
    int base_dmg = 4;
    int base_imp = 12;
    int windup = 0;
    double speed = 1048.0;
    double ideal_range = 6000.0;
    double max_range = 9000.0;
    double proj_r = 80.0;
    double splash_r = 0.0;
    double knockback = 0.0;
    bool hitscan = false;
    bool homing = false;
    bool pierces_guard = false;
    bool deployable = false;
    bool is_wall = false;
    bool is_anchor = false;
};

WeaponSpec get_payload_spec(const std::string& id) {
    if (id == "PULSE_RIFLE") {
        return {6, 4, 12, 0, 1048.4, 6000.0, 9000.0, 80.0, 0.0, 0.0, false, false, false, false, false, false};
    }
    if (id == "SHOTGUN_PELLET") {
        return {14, 9, 30, 0, 948.8, 3500.0, 5500.0, 65.0, 0.0, 150.0, false, false, false, false, false, false};
    }
    if (id == "BAZOOKA") {
        return {18, 10, 42, 3, 519.2, 11500.0, 14000.0, 140.0, 1600.0, 1400.0, false, false, false, false, false, false};
    }
    if (id == "RAIL_BEAM") {
        return {26, 18, 36, 4, 999999.0, 13800.0, 14000.0, 90.0, 0.0, 0.0, true, false, true, false, false, false};
    }
    if (id == "MISSILE") {
        return {12, 6, 20, 0, 479.2, 11500.0, 13000.0, 100.0, 0.0, 0.0, false, true, false, false, false, false};
    }
    if (id == "PROX_MINE") {
        return {14, 8, 38, 0, 379.1, 2500.0, 3800.0, 160.0, 1500.0, 400.0, false, false, false, true, false, false};
    }
    if (id == "GRAV_WELL") {
        return {20, 2, 16, 3, 319.1, 3200.0, 5200.0, 180.0, 2600.0, 0.0, false, false, false, false, false, false};
    }
    if (id == "DRONE_POD") {
        return {24, 16, 40, 0, 0.0, 9500.0, 11500.0, 250.0, 0.0, 0.0, false, false, false, true, false, false};
    }
    if (id == "PRISM_WALL") {
        return {14, 0, 0, 0, 0.0, 4000.0, 6000.0, 1250.0, 0.0, 0.0, false, false, false, true, true, false};
    }
    if (id == "PHASE_ANCHOR") {
        return {18, 0, 0, 0, 1150.0, 6000.0, 8000.0, 80.0, 0.0, 0.0, false, false, false, false, false, true};
    }
    return {};
}

bool is_modifier(const std::string& id) {
    return id == "HIGH_VEL" || id == "HIGH_IMPACT" || id == "RICOCHET_MOD" || id == "PIERCE";
}

bool is_trigger_or_flow(const std::string& id) {
    return id == "DUAL_SALVO" || id == "TRIG_IMPACT" || id == "TRIG_TIMER" || id == "TRIG_TRAIL";
}

bool is_plugin(const std::string& id) {
    return is_modifier(id) || is_trigger_or_flow(id);
}

int plugin_attn(const std::string& id) {
    if (id == "HIGH_VEL") return 6;
    if (id == "HIGH_IMPACT") return 10;
    if (id == "RICOCHET_MOD") return 5;
    if (id == "PIERCE") return 8;
    if (id == "DUAL_SALVO") return 8;
    if (id == "TRIG_IMPACT") return 10;
    if (id == "TRIG_TIMER") return 8;
    if (id == "TRIG_TRAIL") return 12;
    return 0;
}

bool trail_repeats(const std::string& child) {
    return child == "PULSE_RIFLE" || child == "SHOTGUN_PELLET" || child == "MISSILE" || child == "PROX_MINE";
}

struct ParsedGroup {
    int start_slot = 0;
    std::string root;
    std::string plugin;
    std::string child;
    int attn_cost = 6;
    int windup = 0;
    int est_dmg = 4;
    int est_imp = 12;
    double speed = 1048.4;
    double ideal_range = 6000.0;
    double max_range = 9000.0;
    double proj_r = 80.0;
    double splash_r = 0.0;
    double knockback = 0.0;
    bool hitscan = false;
    bool homing = false;
    bool pierces_guard = false;
    bool deployable = false;
    bool is_wall = false;
    bool is_anchor = false;
    bool ricochet = false;
    bool pierce = false;
};

struct ParsedLoadout {
    bool has_fire_control = false;
    bool has_circuit_breaker = false;
    bool has_return_beacon = false;
    bool has_parry_reply = false;
    bool has_recon_beacon = false;
    bool has_kv_compress = false;
    bool has_overcharge = false;
    bool has_direct_boost = false;
    bool has_rail_beam = false;
    bool has_bazooka = false;
    bool has_zero_windup_poke = false;
    std::vector<ParsedGroup> groups;
    int full_mask = 0;
};

ParsedLoadout parse_kit(const bot::Loadout& kit) {
    ParsedLoadout out;
    for (const auto& o : kit.os) {
        if (o == "FIRE_CONTROL") out.has_fire_control = true;
        if (o == "CIRCUIT_BREAKER") out.has_circuit_breaker = true;
        if (o == "RETURN_BEACON") out.has_return_beacon = true;
        if (o == "PARRY_REPLY") out.has_parry_reply = true;
        if (o == "RECON_BEACON") out.has_recon_beacon = true;
        if (o == "KV_COMPRESS") out.has_kv_compress = true;
        if (o == "OVERCHARGE_CORE") out.has_overcharge = true;
        if (o == "DIRECT_BOOST") out.has_direct_boost = true;
    }
    int n = static_cast<int>(kit.slots.size());
    int i = 0;
    while (i < n) {
        const std::string& root = kit.slots[i];
        if (root == "EMPTY") {
            ++i;
            continue;
        }
        ParsedGroup g;
        g.start_slot = i;
        g.root = root;
        ++i;
        WeaponSpec rs = get_payload_spec(root);
        int raw_cost = rs.base_attn;
        g.windup = rs.windup;
        g.est_dmg = rs.base_dmg;
        g.est_imp = rs.base_imp;
        g.speed = rs.speed;
        g.ideal_range = rs.ideal_range;
        g.max_range = rs.max_range;
        g.proj_r = rs.proj_r;
        g.splash_r = rs.splash_r;
        g.knockback = rs.knockback;
        g.hitscan = rs.hitscan;
        g.homing = rs.homing;
        g.pierces_guard = rs.pierces_guard;
        g.deployable = rs.deployable;
        g.is_wall = rs.is_wall;
        g.is_anchor = rs.is_anchor;

        if (root == "RAIL_BEAM") out.has_rail_beam = true;
        if (root == "BAZOOKA") out.has_bazooka = true;

        if (i < n && is_plugin(kit.slots[i])) {
            g.plugin = kit.slots[i];
            ++i;
            raw_cost += plugin_attn(g.plugin);
            if (g.plugin == "HIGH_VEL") {
                if (!g.hitscan) g.speed *= 1.45;
                if (g.root != "PROX_MINE" && g.root != "PHASE_ANCHOR" && !g.hitscan) {
                    g.ideal_range *= 1.35;
                    g.max_range *= 1.35;
                }
            } else if (g.plugin == "HIGH_IMPACT") {
                g.est_imp += 18;
                g.proj_r *= 1.5;
                g.splash_r *= 1.5;
                g.knockback *= 1.6;
                if (!g.hitscan) g.speed *= 0.75;
            } else if (g.plugin == "RICOCHET_MOD") {
                g.ricochet = true;
            } else if (g.plugin == "PIERCE") {
                g.pierce = true;
            } else if (is_trigger_or_flow(g.plugin) && i < n) {
                g.child = kit.slots[i];
                ++i;
                WeaponSpec cs = get_payload_spec(g.child);
                if (g.child == "RAIL_BEAM") out.has_rail_beam = true;
                if (g.child == "BAZOOKA") out.has_bazooka = true;
                g.windup = std::max(g.windup, cs.windup);
                int mult = (g.plugin == "TRIG_TRAIL" && g.root != "PHASE_ANCHOR" && trail_repeats(g.child)) ? 2 : 1;
                raw_cost += mult * cs.base_attn;
                g.est_dmg += cs.base_dmg;
                g.est_imp += cs.base_imp;
            }
        }
        if (kit.chip_id == "NEURAL_CHIP" && g.est_dmg > 0 && !g.deployable) {
            g.est_dmg = std::max(1, (g.est_dmg * 90) / 100);
        }
        if (out.has_kv_compress) {
            int save = (raw_cost * 15) / 100;
            g.attn_cost = raw_cost - save;
        } else {
            g.attn_cost = raw_cost;
        }
        if (out.has_overcharge && g.est_dmg > 0 && !g.deployable) {
            int bonus = std::max(g.est_dmg >= 6 ? 1 : 0, (g.est_dmg * 10) / 100);
            g.est_dmg += bonus;
        }
        if (g.windup == 0 && !g.is_wall && !g.is_anchor && g.root != "PROX_MINE") {
            out.has_zero_windup_poke = true;
        }
        out.full_mask |= (1 << g.start_slot);
        out.groups.push_back(g);
    }
    return out;
}

struct TrackedEnemy {
    bool ever_seen = false;
    bool alive = true;
    bool currently_visible = false;
    double x = 12000.0;
    double y = 8000.0;
    double vx = 0.0;
    double vy = 0.0;
    int aimx = 1024;
    int aimy = 0;
    int ap = 200;
    int max_ap = 200;
    int attn = 100;
    std::string mode = "FREE";
    int ph = 0;
    int est_ph = 0;
    int qb_cd = 0;
    int guard_cd = 0;
    int melee_cd = 0;
    int stagger_t = 0;
    int guard_t = 0;
    int qb_iframe = 0;
    int lag = 0;
    int seen_t = -1000;
};

struct BotState {
    bool initialized = false;
    int last_t = -1;
    int cached_topo_wave = -99;
    int cached_topo_t = -99;
    int cached_bfs_r = -1;
    int cached_bfs_c = -1;
    int cached_bfs_t = -99;
    std::array<ParsedLoadout, 4> kits{};
    std::array<TrackedEnemy, 4> enemies{};
    std::vector<int> seen_proj_ids;
    std::vector<uint8_t> cell_wall_ok;  // static 406mm wall-clearance check per cell center
    std::vector<uint8_t> cell_passable; // dynamic passable check (wall + not pinched against abyss!)
    std::vector<double> cell_abyss_clr; // cached clearance to abyss at cell center
    std::vector<int> dead_at;           // rows * cols
    std::vector<int> latest_depart;     // rows * cols
    std::vector<int> bfs_dist;          // rows * cols
    int strafe_sign = 1;
    int strafe_flip_t = 0;
    int partial_idle_ticks = 0;
};

BotState G;

inline double sqr(double v) { return v * v; }
inline double dist2(double x1, double y1, double x2, double y2) { return sqr(x1 - x2) + sqr(y1 - y2); }
inline double dist(double x1, double y1, double x2, double y2) { return std::hypot(x1 - x2, y1 - y2); }

inline bool in_grid(const bot::Match& m, int r, int c) {
    return r >= 0 && r < m.rows && c >= 0 && c < m.cols;
}

int cell_dead_at(const bot::Match& m, int r, int c) {
    if (!in_grid(m, r, c)) return 0;
    char ter = m.terrain[r][c];
    if (ter == '#' || ter == '~') return 0;
    char w = m.waves[r][c];
    if (w >= '0' && w <= '5') {
        int wn = w - '0';
        if (wn <= m.wave) return 0;
        return m.shrink_start + wn * m.shrink_every;
    }
    return INF;
}

bool is_abyss_now(const bot::Match& m, int r, int c, int horizon_steps = 0) {
    if (!in_grid(m, r, c)) return true;
    char ter = m.terrain[r][c];
    if (ter == '~') return true;
    if (ter == '#') return false;
    char w = m.waves[r][c];
    if (w >= '0' && w <= '5') {
        int wn = w - '0';
        if (wn <= m.wave) return true;
        int collapse_t = m.shrink_start + wn * m.shrink_every;
        if (m.t + horizon_steps >= collapse_t) return true;
    }
    return false;
}

bool hits_wall_or_oob(const bot::Match& m, double x, double y, double rad = 405.0) {
    double W = static_cast<double>(m.cols * m.cell);
    double H = static_cast<double>(m.rows * m.cell);
    if (x < rad || y < rad || x > W - rad || y > H - rad) return true;
    int c0 = std::max(0, static_cast<int>((x - rad) / m.cell));
    int c1 = std::min(m.cols - 1, static_cast<int>((x + rad) / m.cell));
    int r0 = std::max(0, static_cast<int>((y - rad) / m.cell));
    int r1 = std::min(m.rows - 1, static_cast<int>((y + rad) / m.cell));
    for (int r = r0; r <= r1; ++r) {
        for (int c = c0; c <= c1; ++c) {
            if (m.terrain[r][c] == '#') {
                double x0 = c * m.cell;
                double y0 = r * m.cell;
                double cx = std::clamp(x, x0, x0 + m.cell);
                double cy = std::clamp(y, y0, y0 + m.cell);
                if (dist2(x, y, cx, cy) < rad * rad) return true;
            }
        }
    }
    return false;
}

double min_abyss_clearance(const bot::Match& m, double x, double y, int horizon_steps = 8) {
    double W = static_cast<double>(m.cols * m.cell);
    double H = static_cast<double>(m.rows * m.cell);
    double best = std::min({x, y, W - x, H - y});
    if (best <= 0.0) return 0.0;
    int cr = static_cast<int>(y / m.cell);
    int cc = static_cast<int>(x / m.cell);
    if (is_abyss_now(m, cr, cc, horizon_steps)) return 0.0;
    double best2 = best * best;
    int search_cells = 3;
    for (int r = std::max(0, cr - search_cells); r <= std::min(m.rows - 1, cr + search_cells); ++r) {
        for (int c = std::max(0, cc - search_cells); c <= std::min(m.cols - 1, cc + search_cells); ++c) {
            if (is_abyss_now(m, r, c, horizon_steps)) {
                double x0 = c * m.cell;
                double y0 = r * m.cell;
                double nx = std::clamp(x, x0, x0 + m.cell);
                double ny = std::clamp(y, y0, y0 + m.cell);
                best2 = std::min(best2, dist2(x, y, nx, ny));
            }
        }
    }
    return std::sqrt(best2);
}

bool is_point_safe(const bot::Match& m, double x, double y, int horizon_steps = 8, double min_abyss_mm = 180.0) {
    if (hits_wall_or_oob(m, x, y, 403.0)) return false;
    int r = static_cast<int>(y / m.cell);
    int c = static_cast<int>(x / m.cell);
    if (!in_grid(m, r, c) || is_abyss_now(m, r, c, horizon_steps)) return false;
    if (min_abyss_mm > 0.0 && min_abyss_clearance(m, x, y, horizon_steps) < min_abyss_mm) return false;
    return true;
}

bool has_projectile_los(const bot::Match& m, double x1, double y1, double x2, double y2, double proj_r, bool check_prism = true) {
    double d = dist(x1, y1, x2, y2);
    if (d < 1.0) return true;
    double W = static_cast<double>(m.cols * m.cell);
    double H = static_cast<double>(m.rows * m.cell);
    double check_r = std::max(20.0, proj_r * 0.85);
    double r2 = check_r * check_r;
    int steps = std::max(2, static_cast<int>(d / 250.0));
    double inv_steps = 1.0 / steps;
    double dx = (x2 - x1) * inv_steps;
    double dy = (y2 - y1) * inv_steps;
    double px = x1, py = y1;
    for (int i = 1; i < steps; ++i) {
        px += dx;
        py += dy;
        if (px < check_r || py < check_r || px > W - check_r || py > H - check_r) return false;
        int cc = static_cast<int>(px / m.cell);
        int cr = static_cast<int>(py / m.cell);
        if (m.terrain[cr][cc] == '#') return false;
        int c0 = std::max(0, static_cast<int>((px - check_r) / m.cell));
        int c1 = std::min(m.cols - 1, static_cast<int>((px + check_r) / m.cell));
        int r0 = std::max(0, static_cast<int>((py - check_r) / m.cell));
        int r1 = std::min(m.rows - 1, static_cast<int>((py + check_r) / m.cell));
        if (c0 != c1 || r0 != r1) {
            for (int r = r0; r <= r1; ++r) {
                for (int c = c0; c <= c1; ++c) {
                    if (m.terrain[r][c] == '#') {
                        double x0 = c * m.cell, y0 = r * m.cell;
                        double nx = std::clamp(px, x0, x0 + m.cell);
                        double ny = std::clamp(py, y0, y0 + m.cell);
                        if (dist2(px, py, nx, ny) < r2) return false;
                    }
                }
            }
        }
    }
    if (check_prism) {
        double vx = x2 - x1, vy = y2 - y1;
        double vv = vx * vx + vy * vy;
        for (const auto& e : m.entities) {
            if (e.kind == "PRISM_WALL") {
                double t = std::clamp(((e.x - x1) * vx + (e.y - y1) * vy) / vv, 0.0, 1.0);
                if (dist2(x1 + t * vx, y1 + t * vy, e.x, e.y) < sqr(950.0 + proj_r)) return false;
            }
        }
    }
    return true;
}

// Recompute collapse topology with STRICT 406mm wall-clearance (fixes radar_fog wall-pinch trap H1-1153!)
void update_topology(const bot::Match& m) {
    if (G.cached_topo_wave == m.wave && m.t - G.cached_topo_t < 6) return;
    G.cached_topo_wave = m.wave;
    G.cached_topo_t = m.t;

    int N = m.rows * m.cols;
    G.dead_at.assign(N, 0);
    G.latest_depart.assign(N, -1);
    G.cell_abyss_clr.assign(N, 0.0);
    G.cell_passable = G.cell_wall_ok;

    int max_dead = 0;
    std::queue<int> aq;
    std::vector<int> adist(N, INF);
    for (int r = 0; r < m.rows; ++r) {
        for (int c = 0; c < m.cols; ++c) {
            int idx = r * m.cols + c;
            int d = cell_dead_at(m, r, c);
            // If cell is blocked by 406mm wall collider, mark dead_at = 0 so topology NEVER routes through it!
            if (!G.cell_wall_ok[idx]) d = 0;
            G.dead_at[idx] = d;
            if (d > max_dead) max_dead = d;
            if (is_abyss_now(m, r, c, 20) || r == 0 || c == 0 || r == m.rows - 1 || c == m.cols - 1) {
                adist[idx] = 0;
                aq.push(idx);
            }
        }
    }

    constexpr int adr[4] = {-1, 1, 0, 0};
    constexpr int adc[4] = {0, 0, -1, 1};
    while (!aq.empty()) {
        int u = aq.front();
        aq.pop();
        int ur = u / m.cols, uc = u % m.cols;
        for (int k = 0; k < 4; ++k) {
            int vr = ur + adr[k], vc = uc + adc[k];
            if (in_grid(m, vr, vc) && adist[vr * m.cols + vc] == INF) {
                adist[vr * m.cols + vc] = adist[u] + 1;
                aq.push(vr * m.cols + vc);
            }
        }
    }
    for (int idx = 0; idx < N; ++idx) {
        G.cell_abyss_clr[idx] = std::min(6, adist[idx]) * static_cast<double>(m.cell);
    }

    using PII = std::pair<int, int>;
    std::priority_queue<PII> pq;
    int safe_threshold = (max_dead >= INF) ? INF : max_dead;
    for (int idx = 0; idx < N; ++idx) {
        if (G.cell_passable[idx] && G.dead_at[idx] >= safe_threshold && G.dead_at[idx] > 0) {
            int start_val = (G.dead_at[idx] >= INF) ? 200000 : (G.dead_at[idx] - 14);
            G.latest_depart[idx] = start_val;
            pq.push({start_val, idx});
        }
    }

    constexpr int dr[8] = {-1, 1, 0, 0, -1, -1, 1, 1};
    constexpr int dc[8] = {0, 0, -1, 1, -1, 1, -1, 1};
    constexpr int step_cost[8] = {3, 3, 3, 3, 4, 4, 4, 4};

    while (!pq.empty()) {
        auto [cur_t, u] = pq.top();
        pq.pop();
        if (cur_t < G.latest_depart[u]) continue;
        int ur = u / m.cols;
        int uc = u % m.cols;
        for (int dir = 0; dir < 8; ++dir) {
            int vr = ur + dr[dir];
            int vc = uc + dc[dir];
            if (!in_grid(m, vr, vc)) continue;
            int v = vr * m.cols + vc;
            if (!G.cell_passable[v] || G.dead_at[v] <= 0) continue;
            if (dir >= 4) {
                int n1 = ur * m.cols + vc;
                int n2 = vr * m.cols + uc;
                if (!G.cell_passable[n1] || !G.cell_passable[n2] || G.dead_at[n1] <= 0 || G.dead_at[n2] <= 0) {
                    continue;
                }
            }
            int cand = std::min(G.dead_at[v] - 14, cur_t - step_cost[dir]);
            if (cand > G.latest_depart[v]) {
                G.latest_depart[v] = cand;
                pq.push({cand, v});
            }
        }
    }
}

void compute_bfs_to(const bot::Match& m, int tr, int tc) {
    if (G.cached_bfs_r == tr && G.cached_bfs_c == tc && m.t - G.cached_bfs_t < 3 && !G.bfs_dist.empty()) {
        return;
    }
    G.cached_bfs_r = tr;
    G.cached_bfs_c = tc;
    G.cached_bfs_t = m.t;
    int N = m.rows * m.cols;
    G.bfs_dist.assign(N, INF);
    if (!in_grid(m, tr, tc)) return;
    std::queue<int> q;

    int best_seed = -1;
    int best_d2 = INF;
    for (int r = 0; r < m.rows; ++r) {
        for (int c = 0; c < m.cols; ++c) {
            int idx = r * m.cols + c;
            if (!G.cell_passable[idx]) continue;
            if (G.dead_at[idx] <= m.t + 20) continue;
            if (G.latest_depart[idx] < m.t + 30) continue;
            int d2 = (r - tr) * (r - tr) + (c - tc) * (c - tc);
            if (d2 < best_d2) {
                best_d2 = d2;
                best_seed = idx;
            }
        }
    }
    if (best_seed < 0) return;
    G.bfs_dist[best_seed] = 0;
    q.push(best_seed);

    constexpr int dr[4] = {-1, 1, 0, 0};
    constexpr int dc[4] = {0, 0, -1, 1};
    while (!q.empty()) {
        int u = q.front();
        q.pop();
        int ur = u / m.cols;
        int uc = u % m.cols;
        for (int dir = 0; dir < 4; ++dir) {
            int vr = ur + dr[dir];
            int vc = uc + dc[dir];
            if (!in_grid(m, vr, vc)) continue;
            int v = vr * m.cols + vc;
            if (G.bfs_dist[v] < INF || !G.cell_passable[v]) continue;
            if (G.dead_at[v] <= m.t + 18 || G.latest_depart[v] < m.t + 25) continue;
            G.bfs_dist[v] = G.bfs_dist[u] + 1;
            q.push(v);
        }
    }
}

void init_or_update_memory(const bot::Match& m) {
    if (!G.initialized || m.t < G.last_t) {
        G = BotState{};
        G.initialized = true;
        int N = m.rows * m.cols;
        G.cell_wall_ok.assign(N, 0);
        for (int r = 0; r < m.rows; ++r) {
            for (int c = 0; c < m.cols; ++c) {
                if (m.terrain[r][c] != '#' && m.terrain[r][c] != '~') {
                    double cx = (c + 0.5) * m.cell;
                    double cy = (r + 0.5) * m.cell;
                    // Use true 404mm collider radius so cells overlapping walls (like row 5 next to row 6 wall) are NEVER marked passable!
                    if (!hits_wall_or_oob(m, cx, cy, 404.0)) {
                        G.cell_wall_ok[r * m.cols + c] = 1;
                    } else {
                        // Also check if nudging away from wall inside the same cell has a legal spot
                        bool any_sub = false;
                        for (double ox : {-110.0, 0.0, 110.0}) {
                            for (double oy : {-110.0, 0.0, 110.0}) {
                                if (!hits_wall_or_oob(m, cx + ox, cy + oy, 404.0)) any_sub = true;
                            }
                        }
                        if (any_sub) G.cell_wall_ok[r * m.cols + c] = 1;
                    }
                }
            }
        }
        int count = static_cast<int>(m.units.size());
        for (int s = 0; s < count; ++s) {
            G.kits[s] = parse_kit(m.loadouts[s]);
            int max_ap = 200;
            if (m.loadouts[s].frame_id == "LIGHT_FRAME") max_ap = 160;
            if (m.loadouts[s].frame_id == "HEAVY_FRAME") max_ap = 250;
            for (const auto& o : m.loadouts[s].os) {
                if (o == "ASSAULT_ARMOR") max_ap -= 10;
            }
            G.enemies[s].ap = max_ap;
            G.enemies[s].max_ap = max_ap;
            double W = m.cols * m.cell;
            double H = m.rows * m.cell;
            G.enemies[s].x = W - m.units[m.seat].x;
            G.enemies[s].y = H - m.units[m.seat].y;
        }
        G.strafe_sign = (m.seat % 2 == 0) ? 1 : -1;
    }
    G.last_t = m.t;

    int count = static_cast<int>(m.units.size());
    for (int s = 0; s < count; ++s) {
        if (s == m.seat) continue;
        const auto& u = m.units[s];
        auto& tr = G.enemies[s];
        if (u.alive == 0) {
            tr.alive = false;
            tr.currently_visible = false;
            continue;
        }
        tr.alive = true;
        if (u.alive == 1 && u.vis == 1) {
            tr.ever_seen = true;
            tr.currently_visible = true;
            int lag = std::clamp(m.t - u.seen_t, 0, 8);
            tr.lag = lag;
            double cvx = std::clamp(static_cast<double>(u.vx), -480.0, 480.0);
            double cvy = std::clamp(static_cast<double>(u.vy), -480.0, 480.0);
            double px = u.x + cvx * lag * 0.72;
            double py = u.y + cvy * lag * 0.72;
            if (hits_wall_or_oob(m, px, py, 402.0)) {
                px = u.x;
                py = u.y;
            }
            tr.x = px;
            tr.y = py;
            tr.vx = cvx;
            tr.vy = cvy;
            tr.aimx = u.aimx;
            tr.aimy = u.aimy;
            tr.ap = u.ap;
            tr.attn = u.attn;
            tr.mode = u.mode;
            tr.ph = u.ph;
            tr.est_ph = u.ph + lag;
            tr.qb_cd = std::max(0, u.qb_cd - lag);
            tr.guard_cd = std::max(0, u.guard_cd - lag);
            tr.melee_cd = std::max(0, u.melee_cd - lag);
            tr.stagger_t = std::max(0, u.stagger_t - lag);
            tr.guard_t = std::max(0, u.guard_t - lag);
            tr.qb_iframe = (lag == 0) ? u.qb_iframe : 0;
            tr.seen_t = u.seen_t;
        } else {
            tr.currently_visible = false;
            tr.vx *= 0.85;
            tr.vy *= 0.85;
            tr.qb_cd = std::max(0, tr.qb_cd - 1);
            tr.stagger_t = 0;
            tr.guard_t = 0;
            tr.qb_iframe = 0;
            if (m.recon_contacts[s].seen_t > tr.seen_t) {
                tr.ever_seen = true;
                tr.x = m.recon_contacts[s].x;
                tr.y = m.recon_contacts[s].y;
                tr.vx = 0.0;
                tr.vy = 0.0;
                tr.seen_t = m.recon_contacts[s].seen_t;
            }
        }
    }

    for (const auto& p : m.entities) {
        if (p.owner < 0 || p.owner >= count || p.owner == m.seat) continue;
        bool known_id = std::find(G.seen_proj_ids.begin(), G.seen_proj_ids.end(), p.id) != G.seen_proj_ids.end();
        if (!known_id) {
            G.seen_proj_ids.push_back(p.id);
            if (G.seen_proj_ids.size() > 256) {
                G.seen_proj_ids.erase(G.seen_proj_ids.begin(), G.seen_proj_ids.begin() + 64);
            }
            auto& tr = G.enemies[p.owner];
            int shot_t = m.seen - p.age;
            if (!tr.currently_visible && p.age <= 4 && shot_t >= tr.seen_t - 2) {
                double ox = p.x - static_cast<double>(p.vx) * p.age;
                double oy = p.y - static_cast<double>(p.vy) * p.age;
                double W = m.cols * m.cell;
                double H = m.rows * m.cell;
                tr.x = std::clamp(ox, 500.0, W - 500.0);
                tr.y = std::clamp(oy, 500.0, H - 500.0);
                tr.ever_seen = true;
                tr.seen_t = std::max(tr.seen_t, shot_t);
            }
        }
    }
}

struct ThreatInfo {
    bool urgent_rail = false;
    bool urgent_melee = false;
    bool urgent_proj = false;
    bool bazooka_proj = false;
    bool high_impact_proj = false;
    bool has_locked_ray = false;
    int min_tti = 999;
    double src_dx = 0.0;
    double src_dy = 0.0;
    double proj_vx = 0.0;
    double proj_vy = 0.0;
    double ray_ox = 0.0;
    double ray_oy = 0.0;
    double ray_ux = 1.0;
    double ray_uy = 0.0;
};

ThreatInfo analyze_threats(const bot::Match& m) {
    ThreatInfo th;
    const auto& me = m.units[m.seat];
    int bullet_lag = std::clamp(m.t - m.seen, 0, 8);
    int count = static_cast<int>(m.units.size());

    // 1. Lag-compensated enemy RAIL_BEAM / close-range BAZOOKA / MELEE windup detection!
    for (int s = 0; s < count; ++s) {
        if (s == m.seat || !G.enemies[s].alive || !G.enemies[s].currently_visible) continue;
        const auto& tr = G.enemies[s];
        double d = dist(me.x, me.y, tr.x, tr.y);
        if (tr.mode == "MELEE" && d < 3150.0 && tr.est_ph <= 7) {
            th.urgent_melee = true;
            th.min_tti = std::min(th.min_tti, std::max(1, 6 - tr.est_ph));
            th.src_dx = tr.x - me.x;
            th.src_dy = tr.y - me.y;
        }
        if (tr.mode == "CAST_LOCK" && G.kits[s].has_rail_beam && d < 14500.0 && tr.est_ph <= 4) {
            double alen = std::hypot(tr.aimx, tr.aimy);
            if (alen > 1.0) {
                double ux = tr.aimx / alen, uy = tr.aimy / alen;
                double rx = me.x - tr.x, ry = me.y - tr.y;
                double proj = rx * ux + ry * uy;
                double perp = std::abs(rx * uy - ry * ux);
                if (proj > 0.0 && perp < 980.0 && has_projectile_los(m, tr.x, tr.y, me.x, me.y, 60.0)) {
                    th.urgent_rail = true;
                    th.has_locked_ray = true;
                    th.ray_ox = tr.x;
                    th.ray_oy = tr.y;
                    th.ray_ux = ux;
                    th.ray_uy = uy;
                    th.min_tti = std::min(th.min_tti, std::max(1, 4 - tr.est_ph));
                    th.src_dx = tr.x - me.x;
                    th.src_dy = tr.y - me.y;
                    th.proj_vx = ux * 1000.0;
                    th.proj_vy = uy * 1000.0;
                }
            }
        }
    }

    // 2. Incoming enemy projectiles — including full 2400mm splash on [BAZOOKA, HIGH_IMPACT] (fixes H1-0017 Astra ring-outs!)
    for (const auto& p : m.entities) {
        if (p.owner == m.seat) continue;
        if (p.kind == "DRONE_POD" || p.kind == "PRISM_WALL" || p.kind == "RETURN_BEACON" || p.kind == "RECON_BEACON") {
            continue;
        }
        double spd = std::hypot(p.vx, p.vy);
        double px = p.x + static_cast<double>(p.vx) * bullet_lag;
        double py = p.y + static_cast<double>(p.vy) * bullet_lag;
        if (spd < 50.0) continue;

        bool is_baz = (p.kind == "BAZOOKA");
        bool is_hi = ((p.flags & 4) != 0);
        double hit_r = 435.0 + p.r;
        if (is_baz) {
            hit_r += is_hi ? 2450.0 : 1650.0; // Exact 2.4m splash radius for [BAZOOKA, HIGH_IMPACT]!
        } else if (p.kind == "GRAV_WELL") {
            hit_r += 2200.0;
        }

        int max_look = is_baz ? 8 : 5;
        for (int step = 1; step <= max_look; ++step) {
            double fx = px + static_cast<double>(p.vx) * step;
            double fy = py + static_cast<double>(p.vy) * step;
            double my_fx = me.x + me.vx * std::min(step, 2) * 0.5;
            double my_fy = me.y + me.vy * std::min(step, 2) * 0.5;

            // If Bazooka hits a wall along the way, it explodes right there!
            bool wall_det = is_baz && hits_wall_or_oob(m, fx, fy, p.r);
            if (dist(fx, fy, my_fx, my_fy) <= hit_r) {
                if (!th.urgent_proj || step < th.min_tti || (is_baz && !th.bazooka_proj)) {
                    th.urgent_proj = true;
                    th.min_tti = std::min(th.min_tti, step);
                    th.src_dx = px - me.x;
                    th.src_dy = py - me.y;
                    th.proj_vx = p.vx;
                    th.proj_vy = p.vy;
                    if (is_baz) th.bazooka_proj = true;
                    if (is_baz || is_hi || p.kind == "MISSILE" || p.kind == "SHOTGUN_PELLET") {
                        th.high_impact_proj = true;
                    }
                }
                break;
            }
            if (wall_det) break;
        }
    }
    return th;
}

bool can_safely_dash(const bot::Match& m, double dx, double dy) {
    double len = std::hypot(dx, dy);
    if (len < 1e-3) return false;
    double ux = dx / len, uy = dy / len;
    const auto& me = m.units[m.seat];
    bool is_assault = (m.loadouts[m.seat].booster_id == "ASSAULT_BOOSTER");

    if (!is_assault) {
        for (double d : {350.0, 700.0, 1100.0, 1350.0}) {
            double tx = me.x + ux * d;
            double ty = me.y + uy * d;
            if (hits_wall_or_oob(m, tx, ty, 405.0)) return false;
        }
        double land_x = me.x + ux * 1100.0;
        double land_y = me.y + uy * 1100.0;
        double after_x = me.x + ux * 1350.0;
        double after_y = me.y + uy * 1350.0;
        if (!is_point_safe(m, land_x, land_y, 16, 280.0)) return false;
        if (!is_point_safe(m, after_x, after_y, 16, 220.0)) return false;
        int lr = static_cast<int>(land_y / m.cell);
        int lc = static_cast<int>(land_x / m.cell);
        if (G.latest_depart[lr * m.cols + lc] < m.t + 40) return false;
        return true;
    } else {
        for (double d = 400.0; d <= 3300.0; d += 400.0) {
            double tx = me.x + ux * d;
            double ty = me.y + uy * d;
            if (hits_wall_or_oob(m, tx, ty, 405.0)) return false;
        }
        double land_x = me.x + ux * 3200.0;
        double land_y = me.y + uy * 3200.0;
        if (!is_point_safe(m, land_x, land_y, 18, 320.0)) return false;
        int lr = static_cast<int>(land_y / m.cell);
        int lc = static_cast<int>(land_x / m.cell);
        if (G.latest_depart[lr * m.cols + lc] < m.t + 40) return false;
        return true;
    }
}

bool pick_evasive_dash(const bot::Match& m, const ThreatInfo& th, double away_x, double away_y, int& out_ax, int& out_ay) {
    const auto& me = m.units[m.seat];
    double threat_vx = th.proj_vx, threat_vy = th.proj_vy;
    double vlen = std::hypot(threat_vx, threat_vy);
    std::vector<std::pair<double, double>> dirs;
    if (vlen > 1.0) {
        double px = -threat_vy / vlen;
        double py = threat_vx / vlen;
        dirs.push_back({px, py});
        dirs.push_back({-px, -py});
        dirs.push_back({px * 0.8 + away_x * 0.2, py * 0.8 + away_y * 0.2});
        dirs.push_back({-px * 0.8 + away_x * 0.2, -py * 0.8 + away_y * 0.2});
    }
    double alen = std::hypot(away_x, away_y);
    if (alen > 1.0) {
        dirs.push_back({away_x / alen, away_y / alen});
    }
    for (int k = 0; k < 8; ++k) {
        double ang = k * (PI / 4.0);
        dirs.push_back({std::cos(ang), std::sin(ang)});
    }

    double best_score = -1e18;
    bool found = false;
    for (auto [dx, dy] : dirs) {
        if (!can_safely_dash(m, dx, dy)) continue;
        double dlen = std::hypot(dx, dy);
        double ux = dx / dlen, uy = dy / dlen;
        double mid_x = me.x + ux * 550.0;
        double mid_y = me.y + uy * 550.0;
        double lx = me.x + ux * 1100.0;
        double ly = me.y + uy * 1100.0;
        double score = min_abyss_clearance(m, lx, ly, 18) * 0.65;

        if (th.has_locked_ray) {
            // Exact geometric clearance from enemy's locked RAIL_BEAM ray at BOTH step 1 (550mm) and step 2 (1100mm)!
            double p_mid = std::abs((mid_x - th.ray_ox) * th.ray_uy - (mid_y - th.ray_oy) * th.ray_ux);
            double p_end = std::abs((lx - th.ray_ox) * th.ray_uy - (ly - th.ray_oy) * th.ray_ux);
            double min_ray_clr = std::min(p_mid, p_end);
            if (min_ray_clr < 540.0) score -= 8000.0; // Crossing or landing inside the locked laser beam!
            score += std::min(1600.0, p_end) * 2.5 + std::min(1200.0, p_mid) * 1.5;
        } else if (vlen > 1.0) {
            double dot = std::abs((ux * threat_vx + uy * threat_vy) / vlen);
            score += (1.0 - dot) * 1300.0;
        }
        if (alen > 1.0) {
            score += ((ux * away_x + uy * away_y) / alen) * 400.0;
        }
        if (score > best_score) {
            best_score = score;
            out_ax = static_cast<int>(std::round(ux * 10000.0));
            out_ay = static_cast<int>(std::round(uy * 10000.0));
            found = true;
        }
    }
    return found;
}

std::pair<double, double> compute_lead_aim(const bot::Match& m, const ParsedGroup& g, int target_seat) {
    const auto& me = m.units[m.seat];
    const auto& tr = G.enemies[target_seat];
    double d = dist(me.x, me.y, tr.x, tr.y);

    double lead_steps = 0.0;
    if (g.hitscan) {
        lead_steps = (tr.stagger_t >= g.windup || tr.mode == "GUARD" || tr.mode == "CAST_LOCK") ? 0.4 : g.windup * 0.82;
    } else if (g.homing) {
        lead_steps = std::min(6.0, d / std::max(300.0, g.speed) * 0.35);
    } else if (g.speed > 50.0) {
        double travel = std::max(0.0, d - 400.0) / g.speed;
        double damp = (travel <= 5.0) ? 0.85 : (g.splash_r >= 1500.0 ? 0.55 : 0.62);
        if (tr.stagger_t > 0 || tr.mode == "CAST_LOCK" || tr.mode == "GUARD") damp = 0.25;
        lead_steps = g.windup * 0.8 + std::min(14.0, travel) * damp;
    }

    double ax = tr.x + tr.vx * lead_steps;
    double ay = tr.y + tr.vy * lead_steps;
    if (hits_wall_or_oob(m, ax, ay, 380.0)) {
        ax = tr.x;
        ay = tr.y;
    }
    return {ax, ay};
}

} // namespace

bot::Action decide(const bot::Match& m) {
    init_or_update_memory(m);
    const auto& me = m.units[m.seat];
    if (me.alive != 1) return {};

    update_topology(m);

    if (m.t >= G.strafe_flip_t) {
        G.strafe_sign = -G.strafe_sign;
        G.strafe_flip_t = m.t + 18 + ((m.t * 11 + m.seat * 17) % 17);
    }

    const auto& my_kit = G.kits[m.seat];
    const bool is_ffa = (m.units.size() > 2);
    const int count = static_cast<int>(m.units.size());
    const int dash_cost = (m.loadouts[m.seat].booster_id == "ASSAULT_BOOSTER") ? 16 : 8;
    const bool can_dash = (me.mode == "FREE" || me.mode == "GUARD") &&
                          (me.qb_cd == 0 || me.qb_chain_t > 0) &&
                          (me.attn >= dash_cost + 10);

    bool any_enemy_bazooka = false;
    for (int s = 0; s < count; ++s) {
        if (s != m.seat && G.enemies[s].alive && G.kits[s].has_bazooka) {
            any_enemy_bazooka = true;
        }
    }

    ThreatInfo threat = analyze_threats(m);
    if (my_kit.has_circuit_breaker && (me.mode == "CAST_LOCK" || me.mode == "MELEE") &&
        me.break_left > 0 && me.core_cd == 0 && me.ph <= 3) {
        int mr = static_cast<int>(me.y / m.cell);
        int mc = static_cast<int>(me.x / m.cell);
        bool floor_collapsing = is_abyss_now(m, mr, mc, 6);
        if (floor_collapsing || threat.urgent_rail || threat.urgent_melee || threat.bazooka_proj) {
            return {0, 0, 5, me.aimx, me.aimy};
        }
    }

    // 1. Target Selection
    int best_target = -1;
    double best_target_score = -1e18;
    int alive_enemies = 0;
    bool any_visible_enemy = false;
    for (int s = 0; s < count; ++s) {
        if (s == m.seat || !G.enemies[s].alive) continue;
        ++alive_enemies;
        const auto& tr = G.enemies[s];
        double d = dist(me.x, me.y, tr.x, tr.y);
        double score = -d * 0.28;

        if (tr.currently_visible) {
            any_visible_enemy = true;
            score += 2600.0;
            if (has_projectile_los(m, me.x, me.y, tr.x, tr.y, 70.0)) score += 1400.0;
            if (tr.stagger_t >= 5) score += 3800.0;
            if (tr.mode == "CAST_LOCK" || (tr.mode == "MELEE" && tr.est_ph >= 5) || tr.qb_cd >= 4) score += 950.0;
            if (tr.ap <= 24) score += is_ffa ? 5800.0 : 3200.0;
            else if (tr.ap <= 48) score += is_ffa ? 2800.0 : 1300.0;
            else score += (250 - tr.ap) * 4.5;
            if (my_kit.has_bazooka && min_abyss_clearance(m, tr.x, tr.y, 6) < 1500.0) {
                score += 1600.0;
            }
        } else if (tr.ever_seen) {
            int staleness = m.t - tr.seen_t;
            score += std::max(-1500.0, 900.0 - staleness * 18.0);
        }

        if (score > best_target_score) {
            best_target_score = score;
            best_target = s;
        }
    }

    int aim_dx = me.aimx;
    int aim_dy = me.aimy;
    if (best_target >= 0) {
        aim_dx = static_cast<int>(std::round(G.enemies[best_target].x - me.x));
        aim_dy = static_cast<int>(std::round(G.enemies[best_target].y - me.y));
    }
    if (aim_dx == 0 && aim_dy == 0) aim_dx = 1000;

    int my_r = std::clamp(static_cast<int>(me.y / m.cell), 0, m.rows - 1);
    int my_c = std::clamp(static_cast<int>(me.x / m.cell), 0, m.cols - 1);
    int my_slack = G.latest_depart[my_r * m.cols + my_c] - m.t;

    bool ap_ahead_in_duel = false;
    if (!is_ffa && best_target >= 0 && G.enemies[best_target].alive) {
        ap_ahead_in_duel = (me.ap >= G.enemies[best_target].ap + 35);
    }

    // Find safest anchor cell (extra abyss clearance against BAZOOKA opponents!)
    int safe_goal_r = m.rows / 2;
    int safe_goal_c = m.cols / 2;
    double best_anchor_val = -1e18;
    double clr_weight = any_enemy_bazooka ? 0.95 : 0.48;
    for (int r = 0; r < m.rows; ++r) {
        for (int c = 0; c < m.cols; ++c) {
            int idx = r * m.cols + c;
            if (!G.cell_passable[idx] || G.dead_at[idx] <= m.t + 45) continue;
            double cx = (c + 0.5) * m.cell;
            double cy = (r + 0.5) * m.cell;
            double val = std::min(1500, G.latest_depart[idx] - m.t) * 3.2;
            val += G.cell_abyss_clr[idx] * clr_weight;
            if (m.terrain[r][c] == '*' && me.attn < 85) val += 650.0;
            val -= dist(me.x, me.y, cx, cy) * 0.07;
            if (val > best_anchor_val) {
                best_anchor_val = val;
                safe_goal_r = r;
                safe_goal_c = c;
            }
        }
    }

    int bfs_goal_r = safe_goal_r;
    int bfs_goal_c = safe_goal_c;
    if (my_slack >= 105 && best_target >= 0) {
        const auto& tr = G.enemies[best_target];
        bool want_chase = (!is_ffa && (!ap_ahead_in_duel || (!tr.currently_visible && m.t - tr.seen_t > 65))) ||
                          (is_ffa && alive_enemies == 1 && me.ap >= tr.ap - 20) ||
                          (tr.currently_visible && tr.ap <= 28);
        if (want_chase) {
            int er = std::clamp(static_cast<int>(tr.y / m.cell), 0, m.rows - 1);
            int ec = std::clamp(static_cast<int>(tr.x / m.cell), 0, m.cols - 1);
            if (G.cell_passable[er * m.cols + ec] && G.latest_depart[er * m.cols + ec] >= m.t + 75) {
                bfs_goal_r = er;
                bfs_goal_c = ec;
            }
        }
    }
    compute_bfs_to(m, bfs_goal_r, bfs_goal_c);

    double ideal_dist = 7600.0;
    if (best_target >= 0) {
        const auto& tr = G.enemies[best_target];
        if (tr.stagger_t >= 7 && me.melee_cd == 0 && me.attn >= 28) {
            ideal_dist = 1800.0;
        } else if (is_ffa && alive_enemies >= 2) {
            ideal_dist = 8800.0;
        } else if (ap_ahead_in_duel) {
            ideal_dist = 8400.0;
        } else {
            ideal_dist = 7000.0;
        }
    }

    // 2. Movement Sampling — NEVER stand still (`dir == -1` penalized in combat!) so Drones & un-led shots miss!
    int best_mx = 0;
    int best_my = 0;
    double best_move_score = -1e18;
    double step_len = (m.loadouts[m.seat].frame_id == "LIGHT_FRAME") ? 440.0 : 335.0;
    bool combat_active = any_visible_enemy || !m.entities.empty();

    for (int dir = -1; dir < 16; ++dir) {
        double ux = 0.0, uy = 0.0;
        if (dir >= 0) {
            double ang = dir * (2.0 * PI / 16.0);
            ux = std::cos(ang);
            uy = std::sin(ang);
        }
        double nx1 = me.x + me.vx * 0.45 + ux * step_len * 0.75;
        double ny1 = me.y + me.vy * 0.45 + uy * step_len * 0.75;
        double nx2 = me.x + me.vx * 0.55 + ux * step_len * 2.1;
        double ny2 = me.y + me.vy * 0.55 + uy * step_len * 2.1;

        if (dir >= 0 && (hits_wall_or_oob(m, nx1, ny1, 405.0) || hits_wall_or_oob(m, nx2, ny2, 403.0))) {
            continue;
        }
        if (dir < 0) {
            nx2 = me.x + me.vx * 0.7;
            ny2 = me.y + me.vy * 0.7;
            if (hits_wall_or_oob(m, nx2, ny2, 403.0)) {
                nx2 = me.x;
                ny2 = me.y;
            }
        }

        int nr1 = std::clamp(static_cast<int>(ny1 / m.cell), 0, m.rows - 1);
        int nc1 = std::clamp(static_cast<int>(nx1 / m.cell), 0, m.cols - 1);
        int nr2 = std::clamp(static_cast<int>(ny2 / m.cell), 0, m.rows - 1);
        int nc2 = std::clamp(static_cast<int>(nx2 / m.cell), 0, m.cols - 1);

        if (is_abyss_now(m, nr1, nc1, 12) || is_abyss_now(m, nr2, nc2, 16)) continue;

        double mscore = 0.0;
        if (dir < 0 && combat_active) {
            mscore -= 1100.0; // Never sit at v=(0,0) eating DRONE_POD / RAIL_BEAM!
        }

        int slack2 = G.latest_depart[nr2 * m.cols + nc2] - m.t;
        if (slack2 < 24) mscore -= 60000.0;
        else if (slack2 < 95) mscore += slack2 * 140.0;
        else mscore += std::min(slack2, 300) * 6.0;

        double ab_clear = min_abyss_clearance(m, nx2, ny2, 18);
        double safe_band = any_enemy_bazooka ? 1850.0 : 1100.0;
        if (ab_clear < 550.0) mscore -= (550.0 - ab_clear) * 35.0;
        else if (ab_clear < safe_band) mscore -= (safe_band - ab_clear) * (any_enemy_bazooka ? 6.5 : 3.5);
        else mscore += std::min(ab_clear, 2600.0) * 0.30;

        // Anti-Knockback Cliff Awareness: check if enemy knockback vector from nx2 lands in abyss!
        if (any_enemy_bazooka && best_target >= 0 && G.enemies[best_target].alive) {
            const auto& tr = G.enemies[best_target];
            double kx = nx2 - tr.x, ky = ny2 - tr.y;
            double klen = std::hypot(kx, ky);
            if (klen > 1.0 && klen < 15000.0) {
                double pushed_x = nx2 + (kx / klen) * 1500.0;
                double pushed_y = ny2 + (ky / klen) * 1500.0;
                int pr = std::clamp(static_cast<int>(pushed_y / m.cell), 0, m.rows - 1);
                int pc = std::clamp(static_cast<int>(pushed_x / m.cell), 0, m.cols - 1);
                if (is_abyss_now(m, pr, pc, 16)) {
                    mscore -= 1650.0; // Do NOT stand with our back to an abyss pit against Astra/Sol Bazooka!
                }
            }
        }

        int bdist = G.bfs_dist[nr2 * m.cols + nc2];
        if (bdist < INF) {
            double bfs_weight = (my_slack < 105) ? 720.0 : (bdist <= 2 ? 35.0 : 135.0);
            mscore -= bdist * bfs_weight;
        }

        if (m.terrain[nr2][nc2] == '*' && me.attn < 90) {
            mscore += (100 - me.attn) * 15.0;
        }

        int bullet_lag = std::clamp(m.t - m.seen, 0, 8);
        for (const auto& p : m.entities) {
            if (p.owner == m.seat && p.kind != "GRAV_WELL") continue;
            if (p.kind == "DRONE_POD" || p.kind == "PRISM_WALL") continue;
            double px = p.x + static_cast<double>(p.vx) * (bullet_lag + 2);
            double py = p.y + static_cast<double>(p.vy) * (bullet_lag + 2);
            double rad = 540.0 + p.r + (p.kind == "BAZOOKA" ? ((p.flags & 4) ? 2450.0 : 1650.0)
                                                            : (p.kind == "PROX_MINE" ? 1650.0 : 0.0));
            double pd = dist(nx2, ny2, px, py);
            if (pd < rad) {
                mscore -= (rad - pd) * 20.0;
            }
        }

        if (my_slack >= 70 && best_target >= 0) {
            const auto& tr = G.enemies[best_target];
            double td = dist(nx2, ny2, tr.x, tr.y);
            mscore -= std::abs(td - ideal_dist) * 0.28;

            if (tr.currently_visible && dir >= 0) {
                double ex = tr.x - me.x, ey = tr.y - me.y;
                double elen = std::hypot(ex, ey);
                if (elen > 1.0) {
                    double tx = (-ey / elen) * G.strafe_sign;
                    double ty = (ex / elen) * G.strafe_sign;
                    // Strong lateral strafe so DRONE_POD & RAIL_BEAM miss!
                    mscore += (ux * tx + uy * ty) * 520.0;
                }
                bool los_ready = (me.cast_cd == 0 && me.rech_cd == 0 && me.attn >= 26);
                bool has_los_at_n2 = has_projectile_los(m, nx2, ny2, tr.x, tr.y, 80.0);
                if (los_ready && has_los_at_n2) mscore += 340.0;
                if (!los_ready && me.rech_cd > 4 && !has_los_at_n2) mscore += 420.0;
            }

            if (is_ffa) {
                for (int i = 0; i < count; ++i) {
                    if (i == m.seat || !G.enemies[i].alive) continue;
                    double di = dist(nx2, ny2, G.enemies[i].x, G.enemies[i].y);
                    if (di < 3300.0 && G.enemies[i].stagger_t == 0 && G.enemies[i].ap > 25) {
                        mscore -= (3300.0 - di) * 0.75;
                    }
                    for (int j = i + 1; j < count; ++j) {
                        if (j == m.seat || !G.enemies[j].alive) continue;
                        double v1x = G.enemies[i].x - nx2, v1y = G.enemies[i].y - ny2;
                        double v2x = G.enemies[j].x - nx2, v2y = G.enemies[j].y - ny2;
                        double l1 = std::hypot(v1x, v1y), l2 = std::hypot(v2x, v2y);
                        if (l1 > 1.0 && l2 > 1.0 && l1 < 15000.0 && l2 < 15000.0) {
                            double cos_ang = (v1x * v2x + v1y * v2y) / (l1 * l2);
                            if (cos_ang < -0.25) {
                                mscore -= (-0.25 - cos_ang) * 1050.0;
                            }
                        }
                    }
                }
            }
        }

        if (mscore > best_move_score) {
            best_move_score = mscore;
            if (dir < 0) {
                best_mx = 0;
                best_my = 0;
            } else {
                best_mx = static_cast<int>(std::round(ux * 10000.0));
                best_my = static_cast<int>(std::round(uy * 10000.0));
            }
        }
    }

    if (me.mode != "FREE" && me.mode != "GUARD") {
        return {best_mx, best_my, 0, aim_dx, aim_dy};
    }

    // 3. Reactive Defense
    // 3a. Lag-compensated QB evade against RAIL_BEAM (`min_tti <= 3`) & MELEE!
    if ((threat.urgent_rail || threat.urgent_melee) && threat.min_tti <= 3 && can_dash) {
        int dash_ax = 0, dash_ay = 0;
        if (pick_evasive_dash(m, threat, -threat.src_dx, -threat.src_dy, dash_ax, dash_ay)) {
            return {best_mx, best_my, 3, dash_ax, dash_ay};
        }
    }

    // 3b. Collapse escape dash
    if (my_slack < 22 && can_dash && best_mx != 0 && can_safely_dash(m, best_mx, best_my)) {
        return {best_mx, best_my, 3, best_mx, best_my};
    }

    // 3c. Smart GUARD / QB against Projectiles
    if (me.mode == "FREE" && threat.urgent_proj && threat.min_tti <= 3 && me.qb_iframe == 0) {
        bool want_defend = threat.bazooka_proj || threat.high_impact_proj || me.attn < 34 || me.ap < 65;
        if (want_defend) {
            if (me.guard_cd == 0 && me.attn >= 18 && !threat.urgent_melee && !threat.urgent_rail) {
                int gx = static_cast<int>(std::round(threat.src_dx));
                int gy = static_cast<int>(std::round(threat.src_dy));
                if (gx == 0 && gy == 0) gx = aim_dx, gy = aim_dy;
                return {best_mx, best_my, 4, gx, gy};
            }
            if (can_dash && (threat.bazooka_proj || me.attn >= 42)) {
                int dash_ax = 0, dash_ay = 0;
                if (pick_evasive_dash(m, threat, -threat.src_dx, -threat.src_dy, dash_ax, dash_ay)) {
                    return {best_mx, best_my, 3, dash_ax, dash_ay};
                }
            }
        }
    }

    if (me.mode != "FREE") {
        return {best_mx, best_my, 0, aim_dx, aim_dy};
    }

    if (my_kit.has_parry_reply && me.reply_t > 0 && best_target >= 0 && G.enemies[best_target].currently_visible) {
        ParsedGroup reply_spec{};
        reply_spec.speed = 1050.0;
        reply_spec.max_range = 8800.0;
        auto [lx, ly] = compute_lead_aim(m, reply_spec, best_target);
        if (dist(me.x, me.y, lx, ly) <= 8600.0 && has_projectile_los(m, me.x, me.y, lx, ly, 80.0)) {
            return {best_mx, best_my, 5, static_cast<int>(std::round(lx - me.x)), static_cast<int>(std::round(ly - me.y))};
        }
    }

    // 4. Close-Quarters Melee
    if (me.melee_cd == 0 && me.attn >= 28) {
        for (int s = 0; s < count; ++s) {
            if (s == m.seat || !G.enemies[s].alive || !G.enemies[s].currently_visible) continue;
            const auto& tr = G.enemies[s];
            double d = dist(me.x, me.y, tr.x, tr.y);
            bool enemy_shielding = (tr.mode == "GUARD" || tr.guard_t > 0);
            bool enemy_staggered = (tr.stagger_t >= 6);
            bool cqc_brawl = (d <= 2050.0 && (me.rech_cd > 0 || tr.ap <= 24));

            double reach = (m.loadouts[m.seat].melee_id == "PULSE_BLADE") ? 2550.0 :
                           (m.loadouts[m.seat].melee_id == "LASER_WHIP" ? 2350.0 : 1280.0);

            if (d <= reach && (enemy_staggered || enemy_shielding || cqc_brawl)) {
                double mx_aim = tr.x + tr.vx * 3.0 - me.x;
                double my_aim = tr.y + tr.vy * 3.0 - me.y;
                double mlen = std::hypot(mx_aim, my_aim);
                if (mlen > 1.0 && has_projectile_los(m, me.x, me.y, tr.x, tr.y, 120.0, false)) {
                    double ux = mx_aim / mlen, uy = my_aim / mlen;
                    bool lunge_safe = true;
                    if (m.loadouts[m.seat].melee_id == "PULSE_BLADE") {
                        for (double ld : {500.0, 950.0, 1400.0}) {
                            double lx = me.x + ux * ld, ly = me.y + uy * ld;
                            if (!hits_wall_or_oob(m, lx, ly, 405.0) && !is_point_safe(m, lx, ly, 18, 280.0)) {
                                lunge_safe = false;
                                break;
                            }
                        }
                    }
                    if (lunge_safe) {
                        return {best_mx, best_my, 2, static_cast<int>(std::round(mx_aim)), static_cast<int>(std::round(my_aim))};
                    }
                }
            }
        }
        // If equipped with LASER_WHIP, clear nearby enemy DRONE_POD / RETURN_BEACON / RECON_BEACON in one 2.5m sweep!
        if (m.loadouts[m.seat].melee_id == "LASER_WHIP" && me.attn >= 42 && !threat.urgent_rail && my_slack >= 50) {
            for (const auto& e : m.entities) {
                if (e.owner != m.seat && (e.kind == "DRONE_POD" || e.kind == "RETURN_BEACON")) {
                    double ed = dist(me.x, me.y, e.x, e.y);
                    if (ed <= 2400.0 && has_projectile_los(m, me.x, me.y, e.x, e.y, 80.0, false)) {
                        return {best_mx, best_my, 2, e.x - me.x, e.y - me.y};
                    }
                }
            }
        }
    }

    // 5. Smart Weapon Group Scheduling (with Anti-QB-Dodge Discipline for RAIL_BEAM!)
    if (me.cast_cd == 0 && me.rech_cd == 0 && !my_kit.groups.empty()) {
        int chosen_act = 0;
        int chosen_ax = aim_dx;
        int chosen_ay = aim_dy;
        double best_fire_val = 0.0;

        bool have_ready_zero_windup = false;
        for (const auto& g : my_kit.groups) {
            if (g.windup == 0 && !g.is_wall && !g.is_anchor && (me.group_mask & (1 << g.start_slot))) {
                if (g.root == "DRONE_POD") {
                    bool active_drone = false;
                    for (const auto& e : m.entities) {
                        if (e.owner == m.seat && e.kind == "DRONE_POD") active_drone = true;
                    }
                    if (!active_drone) have_ready_zero_windup = true;
                } else {
                    have_ready_zero_windup = true;
                }
            }
        }

        for (const auto& g : my_kit.groups) {
            bool available = false;
            int extra_fee = 0;
            int fire_act = 1;

            if (my_kit.has_fire_control) {
                if ((me.group_mask & (1 << g.start_slot)) == 0) continue;
                available = true;
                if (g.start_slot == me.pc) {
                    fire_act = 1;
                    extra_fee = 0;
                } else {
                    fire_act = 10 + g.start_slot;
                    extra_fee = 4;
                }
            } else {
                if (g.start_slot != me.pc) continue;
                available = true;
                fire_act = 1;
                extra_fee = 0;
            }
            if (!available) continue;

            int total_cost = g.attn_cost + extra_fee;
            if (me.attn < total_cost + 10) continue;

            if (g.windup > 0) {
                if (my_slack < g.windup + 26) continue;
                int danger_horizon = threat.bazooka_proj ? (g.windup + 4) : (g.windup + 2);
                if ((threat.urgent_proj || threat.urgent_rail || threat.urgent_melee) && threat.min_tti <= danger_horizon) {
                    continue;
                }
            }

            // Deploy DRONE_POD proactively as autonomous pressure & attention-regen disruptor!
            if (g.root == "DRONE_POD") {
                bool have_my_drone = false;
                for (const auto& e : m.entities) {
                    if (e.owner == m.seat && e.kind == "DRONE_POD") have_my_drone = true;
                }
                if (!have_my_drone && best_target >= 0 &&
                    dist(me.x, me.y, G.enemies[best_target].x, G.enemies[best_target].y) < 11500.0 &&
                    me.attn >= total_cost + 26) {
                    double val = 92.0 - extra_fee * 2.5;
                    if (val > best_fire_val) {
                        best_fire_val = val;
                        chosen_act = fire_act;
                        chosen_ax = aim_dx;
                        chosen_ay = aim_dy;
                    }
                }
                continue;
            }
            if (g.is_wall || g.is_anchor) continue;

            for (int s = 0; s < count; ++s) {
                if (s == m.seat || !G.enemies[s].alive) continue;
                const auto& tr = G.enemies[s];
                bool fog_shot_ok = (!tr.currently_visible && tr.ever_seen && (m.t - tr.seen_t <= 10) &&
                                    g.windup == 0 && !g.hitscan && me.attn >= total_cost + 44);
                if (!tr.currently_visible && !fog_shot_ok) continue;
                if (tr.qb_iframe > 0 && g.windup == 0 && !g.homing) continue;

                auto [lx, ly] = compute_lead_aim(m, g, s);
                double d = dist(me.x, me.y, lx, ly);
                double eff_max = g.hitscan ? (g.max_range - 220.0) : (g.max_range - 280.0);
                if (d > eff_max) continue;
                if (!has_projectile_los(m, me.x, me.y, lx, ly, g.proj_r)) continue;

                bool lethal = (tr.ap <= g.est_dmg + 2);
                bool stagger_punish = (tr.stagger_t >= g.windup + 1);
                // Keep >= 34 attention reserve so our own observation lag stays low and we always afford QB/GUARD!
                int min_reserve = (my_kit.has_rail_beam && G.kits[s].has_rail_beam) ? 34 : 26;
                if (!lethal && !stagger_punish && me.attn - total_cost < min_reserve) continue;

                double hit_prob = 0.72;
                if (g.hitscan) {
                    // CRITICAL ANTI-NEON UPGRADE: Check if target can trivially QB-dodge our 4-step RAIL_BEAM!
                    bool enemy_locked_or_shield = stagger_punish || tr.mode == "GUARD" || tr.guard_t > 0 ||
                                                  tr.mode == "CAST_LOCK" || tr.mode == "CANCEL_RECOVERY" ||
                                                  (tr.mode == "MELEE" && tr.est_ph >= 3);
                    bool enemy_qb_unavailable = (tr.qb_cd >= 3) || (tr.attn < 34);
                    // Check if enemy in FFA is looking elsewhere (distracted!)
                    bool distracted_ffa = false;
                    if (is_ffa) {
                        double al = std::hypot(tr.aimx, tr.aimy);
                        double rx = me.x - tr.x, ry = me.y - tr.y;
                        double rl = std::hypot(rx, ry);
                        if (al > 1.0 && rl > 1.0 && ((tr.aimx * rx + tr.aimy * ry) / (al * rl)) < 0.35) {
                            distracted_ffa = true;
                        }
                    }

                    if (enemy_locked_or_shield || enemy_qb_unavailable) {
                        hit_prob = 0.96; // Guaranteed / un-dodgeable window!
                    } else if (distracted_ffa || d < 4800.0) {
                        hit_prob = 0.76;
                    } else {
                        // Enemy is FREE with QB ready and high attention -> smart bots WILL QB-dodge!
                        // Bait with Drone/Missiles first unless our zero-windup weapons are spent and we have overflowing attention!
                        if (have_ready_zero_windup && !lethal) {
                            hit_prob = 0.14;
                        } else if (me.attn >= 88) {
                            hit_prob = 0.42;
                        } else {
                            continue;
                        }
                    }
                } else if (g.homing) {
                    hit_prob = (d < g.ideal_range) ? 0.86 : 0.74;
                } else {
                    double travel_steps = d / std::max(250.0, g.speed);
                    hit_prob = std::clamp(1.02 - travel_steps * 0.042, 0.28, 0.92);
                    if (g.splash_r >= 1500.0) hit_prob = std::min(0.94, hit_prob + 0.28);
                    if (stagger_punish || tr.mode == "CAST_LOCK" || tr.qb_cd >= 4) hit_prob = std::min(0.97, hit_prob + 0.25);
                }

                double range_mult = 1.0;
                if (d > g.ideal_range && g.max_range > g.ideal_range) {
                    range_mult = std::clamp(1.0 - 0.65 * (d - g.ideal_range) / (g.max_range - g.ideal_range), 0.30, 1.0);
                }

                if ((tr.mode == "GUARD" || tr.guard_t > 0) && !g.pierces_guard) {
                    hit_prob *= 0.18;
                }
                if ((tr.mode == "GUARD" || tr.guard_t > 0) && g.pierces_guard) {
                    hit_prob = 0.99;
                }

                double val = hit_prob * range_mult * (g.est_dmg * 5.2 + g.est_imp * 1.20);
                if (lethal) val += is_ffa ? 450.0 : 240.0;
                if (is_ffa && tr.ap <= 34) val += 95.0;
                if (s == best_target) val += 14.0;
                if (!tr.currently_visible) val *= 0.45;

                // Ring-out knockback bonus for BAZOOKA!
                if (g.knockback >= 800.0) {
                    double push_ux = (lx - me.x) / std::max(1.0, d);
                    double push_uy = (ly - me.y) / std::max(1.0, d);
                    for (double kd : {0.55, 0.95}) {
                        double pushed_x = tr.x + push_ux * g.knockback * kd;
                        double pushed_y = tr.y + push_uy * g.knockback * kd;
                        int pr = std::clamp(static_cast<int>(pushed_y / m.cell), 0, m.rows - 1);
                        int pc = std::clamp(static_cast<int>(pushed_x / m.cell), 0, m.cols - 1);
                        if (is_abyss_now(m, pr, pc, 8)) {
                            val += 320.0;
                            break;
                        }
                    }
                }

                val -= total_cost * 0.80 + extra_fee * 3.0;

                if (val > best_fire_val) {
                    best_fire_val = val;
                    chosen_act = fire_act;
                    chosen_ax = static_cast<int>(std::round(lx - me.x));
                    chosen_ay = static_cast<int>(std::round(ly - me.y));
                }
            }
        }

        if (chosen_act != 0 && best_fire_val >= 10.0) {
            G.partial_idle_ticks = 0;
            if (chosen_ax == 0 && chosen_ay == 0) chosen_ax = 1000;
            return {best_mx, best_my, chosen_act, chosen_ax, chosen_ay};
        }

        // 6. Tactical Early Reload (`ACT=5` for FIRE_CONTROL)
        if (my_kit.has_fire_control && me.group_mask != 0 && me.group_mask != my_kit.full_mask) {
            ++G.partial_idle_ticks;
            bool only_drone_left = false;
            int rem_groups = 0;
            for (const auto& g : my_kit.groups) {
                if (me.group_mask & (1 << g.start_slot)) {
                    ++rem_groups;
                    if (g.root == "DRONE_POD") only_drone_left = true;
                }
            }
            if (rem_groups > 1) only_drone_left = false;
            bool have_active_drone = false;
            for (const auto& e : m.entities) {
                if (e.owner == m.seat && e.kind == "DRONE_POD") have_active_drone = true;
            }
            // Immediately reload if the ONLY remaining group is DRONE_POD while a drone is already active!
            if ((only_drone_left && have_active_drone) || G.partial_idle_ticks >= 6) {
                G.partial_idle_ticks = 0;
                return {best_mx, best_my, 5, aim_dx, aim_dy};
            }
        } else {
            G.partial_idle_ticks = 0;
        }
    }

    if (can_dash && me.attn >= 68 && my_slack >= 85 && best_target >= 0 && !is_ffa) {
        const auto& tr = G.enemies[best_target];
        double d = dist(me.x, me.y, tr.x, tr.y);
        if (tr.currently_visible && tr.stagger_t >= 10 && d > 2500.0 && d < 3900.0 && me.melee_cd == 0) {
            double dx = tr.x - me.x, dy = tr.y - me.y;
            if (can_safely_dash(m, dx, dy)) {
                return {best_mx, best_my, 3, static_cast<int>(std::round(dx)), static_cast<int>(std::round(dy))};
            }
        }
    }

    return {best_mx, best_my, 0, aim_dx, aim_dy};
}

int main() {
    return bot::run(decide);
}
