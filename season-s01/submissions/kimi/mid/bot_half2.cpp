#include "m1_bot.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <queue>
#include <vector>

namespace {
constexpr int INF = std::numeric_limits<int>::max() / 4;

// 下半场管线：slot0 RAIL_BEAM / slot1 MISSILE / slot2 DRONE_POD
constexpr int SLOT_RAIL = 0;
constexpr int SLOT_MISSILE = 1;
constexpr int SLOT_DRONE = 2;

struct Node {
    int f, g, idx;
    bool operator>(const Node& other) const { return f > other.f; }
};

struct Driver {
    std::array<int, 4> last_x{}, last_y{}, last_t{};
    std::array<int, 4> last_vx{}, last_vy{};
    int target_seat = -1;
    int path_tick = -100;
    std::vector<int> path;

    static long long sq(int x) { return 1LL * x * x; }
    static int distance(int ax, int ay, int bx, int by) {
        return static_cast<int>(std::sqrt(static_cast<double>(sq(ax - bx) + sq(ay - by))));
    }

    bool cell_open(const bot::Match& m, int col, int row, bool future) const {
        if (col < 0 || row < 0 || col >= m.cols || row >= m.rows) return false;
        if (m.terrain[row][col] == '#' || m.terrain[row][col] == '~') return false;
        const char w = m.waves[row][col];
        if (w != '.') {
            const int wave = w - '0';
            if (wave <= m.wave) return false;
            if (future && wave == m.wave + 1) {
                const int collapse_tick = m.shrink_start + wave * m.shrink_every;
                if (collapse_tick - m.t <= 70) return false;
            }
        }
        return true;
    }

    bool point_safe(const bot::Match& m, int x, int y, bool future = true) const {
        if (x < 250 || y < 250 || x >= m.cols * m.cell - 250 || y >= m.rows * m.cell - 250) return false;
        static const int dx[] = {0, 300, 0, -300, 0};
        static const int dy[] = {0, 0, 300, 0, -300};
        for (int i = 0; i < 5; ++i) {
            const int px = x + dx[i], py = y + dy[i];
            if (!cell_open(m, px / m.cell, py / m.cell, future)) return false;
        }
        return true;
    }

    int edge_risk(const bot::Match& m, int x, int y) const {
        const int col = x / m.cell, row = y / m.cell;
        int risk = 0;
        for (int dr = -2; dr <= 2; ++dr) for (int dc = -2; dc <= 2; ++dc) {
            if (cell_open(m, col + dc, row + dr, false)) continue;
            const int ring = std::max(std::abs(dc), std::abs(dr));
            risk += (3 - ring) * (3 - ring);
        }
        return risk;
    }

    bool line_of_sight(const bot::Match& m, int x0, int y0, int x1, int y1) const {
        const int d = distance(x0, y0, x1, y1);
        const int steps = std::max(1, d / 220);
        for (int i = 1; i < steps; ++i) {
            const int x = x0 + (x1 - x0) * i / steps;
            const int y = y0 + (y1 - y0) * i / steps;
            if (x < 0 || y < 0 || x >= m.cols * m.cell || y >= m.rows * m.cell) return false;
            if (m.terrain[y / m.cell][x / m.cell] == '#') return false;
        }
        return true;
    }

    // 激光会被棱镜墙挡下：开火前检查射线路径附近的棱镜墙
    bool prism_blocked(const bot::Match& m, int x0, int y0, int x1, int y1) const {
        const double dx = x1 - x0, dy = y1 - y0;
        const double len2 = dx * dx + dy * dy;
        if (len2 <= 0) return false;
        for (const auto& p : m.entities) {
            if (p.kind != "PRISM_WALL") continue;
            double t = ((p.x - x0) * dx + (p.y - y0) * dy) / len2;
            t = std::clamp(t, 0.0, 1.0);
            const int px = x0 + static_cast<int>(dx * t), py = y0 + static_cast<int>(dy * t);
            if (distance(px, py, p.x, p.y) < 1500) return true;
        }
        return false;
    }

    bool has_weapon(const bot::Match& m, int seat, const std::string& id) const {
        if (seat < 0 || seat >= static_cast<int>(m.loadouts.size())) return false;
        const auto& lo = m.loadouts[seat];
        return std::find(lo.slots.begin(), lo.slots.end(), id) != lo.slots.end();
    }

    int nearest_safe_goal(const bot::Match& m, int gx, int gy) const {
        const int gc = std::clamp(gx / m.cell, 0, m.cols - 1);
        const int gr = std::clamp(gy / m.cell, 0, m.rows - 1);
        int best = -1, best_cost = INF;
        for (int r = 0; r < m.rows; ++r) for (int c = 0; c < m.cols; ++c) {
            if (!cell_open(m, c, r, true)) continue;
            int edge = 0;
            for (int dr = -1; dr <= 1; ++dr) for (int dc = -1; dc <= 1; ++dc) {
                if (!cell_open(m, c + dc, r + dr, false)) ++edge;
            }
            const int cost = 10 * (std::abs(c - gc) + std::abs(r - gr)) + edge * 2;
            if (cost < best_cost) { best_cost = cost; best = r * m.cols + c; }
        }
        return best;
    }

    void rebuild_path(const bot::Match& m, int gx, int gy) {
        path.clear();
        path_tick = m.t;
        const int sc = std::clamp(m.units[m.seat].x / m.cell, 0, m.cols - 1);
        const int sr = std::clamp(m.units[m.seat].y / m.cell, 0, m.rows - 1);
        const int start = sr * m.cols + sc;
        const bool evacuate = !cell_open(m, sc, sr, true) && cell_open(m, sc, sr, false);
        int goal = nearest_safe_goal(m, gx, gy);
        if (goal < 0) return;
        const int n = m.cols * m.rows;
        std::vector<int> gs(n, INF), parent(n, -1);
        std::vector<bool> closed(n, false);
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
        gs[start] = 0;
        const int goal_c = goal % m.cols, goal_r = goal / m.cols;
        auto heuristic = [&](int idx) {
            const int dx = std::abs(idx % m.cols - goal_c), dy = std::abs(idx / m.cols - goal_r);
            return 10 * (dx + dy) - 6 * std::min(dx, dy);
        };
        open.push({heuristic(start), 0, start});
        static const int dc[] = {1, -1, 0, 0, 1, 1, -1, -1};
        static const int dr[] = {0, 0, 1, -1, 1, -1, 1, -1};
        while (!open.empty()) {
            const Node cur = open.top(); open.pop();
            if (closed[cur.idx]) continue;
            closed[cur.idx] = true;
            if (cur.idx == goal) break;
            const int c = cur.idx % m.cols, r = cur.idx / m.cols;
            for (int k = 0; k < 8; ++k) {
                const int nc = c + dc[k], nr = r + dr[k];
                if (!cell_open(m, nc, nr, !evacuate)) continue;
                if (k >= 4 && (!cell_open(m, c + dc[k], r, !evacuate) || !cell_open(m, c, r + dr[k], !evacuate))) continue;
                const int ni = nr * m.cols + nc;
                int edge = 0;
                for (int ar = -1; ar <= 1; ++ar) for (int ac = -1; ac <= 1; ++ac) {
                    if (!cell_open(m, nc + ac, nr + ar, false)) ++edge;
                }
                const char w = m.waves[nr][nc];
                const int wave_cost = w == '.' ? 0 : 3 * (w - '0' - m.wave);
                const int ng = cur.g + (k < 4 ? 10 : 14) + edge * 9 + wave_cost;
                if (ng < gs[ni]) {
                    gs[ni] = ng; parent[ni] = cur.idx;
                    open.push({ng + heuristic(ni), ng, ni});
                }
            }
        }
        if (goal != start && parent[goal] < 0) return;
        for (int at = goal; at >= 0; at = parent[at]) {
            path.push_back(at);
            if (at == start) break;
        }
        std::reverse(path.begin(), path.end());
    }

    bot::Action navigate(const bot::Match& m, int gx, int gy, int ax, int ay) {
        const auto& self = m.units[m.seat];
        if (m.t - path_tick >= 3 || path.empty()) rebuild_path(m, gx, gy);
        while (path.size() > 1) {
            const int idx = path[1];
            const int wx = (idx % m.cols) * m.cell + m.cell / 2;
            const int wy = (idx / m.cols) * m.cell + m.cell / 2;
            if (distance(self.x, self.y, wx, wy) < 230) path.erase(path.begin());
            else break;
        }
        if (path.size() > 1) {
            const int idx = path[1];
            const int wx = (idx % m.cols) * m.cell + m.cell / 2;
            const int wy = (idx / m.cols) * m.cell + m.cell / 2;
            return {wx - self.x, wy - self.y, 0, ax, ay};
        }
        const int dx = gx - self.x, dy = gy - self.y;
        const int len = std::max(1, std::max(std::abs(dx), std::abs(dy)));
        const int sc = std::clamp(self.x / m.cell, 0, m.cols - 1);
        const int sr = std::clamp(self.y / m.cell, 0, m.rows - 1);
        const bool evacuate = !cell_open(m, sc, sr, true) && cell_open(m, sc, sr, false);
        if (point_safe(m, self.x + dx * 350 / len, self.y + dy * 350 / len, !evacuate)) return {dx, dy, 0, ax, ay};
        return {0, 0, 0, ax, ay};
    }

    // 激光主炮射程 14 米，环绕半径从 3.9 米放宽到 6.2 米
    bot::Action combat_move(const bot::Match& m, const bot::Unit& target, int ax, int ay) {
        const auto& self = m.units[m.seat];
        const int d = distance(self.x, self.y, target.x, target.y);
        if (d > 7500) return navigate(m, target.x, target.y, ax, ay);
        const int tx = target.x - self.x, ty = target.y - self.y;
        const int len = std::max(1, std::max(std::abs(tx), std::abs(ty)));
        const int ux = tx * 1000 / len, uy = ty * 1000 / len;
        std::array<std::pair<int, int>, 10> dirs{{
            {0, 0}, {ux, uy}, {-ux, -uy}, {-uy, ux}, {uy, -ux},
            {ux - uy, uy + ux}, {ux + uy, uy - ux},
            {-ux - uy, -uy + ux}, {-ux + uy, -uy - ux}, {self.vx, self.vy}
        }};
        double best_score = 1e100;
        std::pair<int, int> best{0, 0};
        for (const auto& dir : dirs) {
            const int mag = std::max(1, std::max(std::abs(dir.first), std::abs(dir.second)));
            const int mx = dir.first * 1000 / mag, my = dir.second * 1000 / mag;
            const int nx = self.x + mx * 330 / 1000, ny = self.y + my * 330 / 1000;
            const int fx = self.x + mx * 800 / 1000, fy = self.y + my * 800 / 1000;
            if (!point_safe(m, nx, ny) || !point_safe(m, fx, fy)) continue;
            const int nd = distance(nx, ny, target.x, target.y);
            double score = std::abs(nd - 5600) / 100.0;
            if (d > 7500 && dir.first == 0 && dir.second == 0) score += 100;
            if (d < 1900 && (dir.first * tx + dir.second * ty > 0)) score += 80;
            score += distance(nx, ny, m.cols * m.cell / 2, m.rows * m.cell / 2) / 2500.0;
            score += edge_risk(m, nx, ny) * 4.0;
            for (const auto& u : m.units) {
                if (u.seat == m.seat || u.seat == target.seat || u.alive != 1 || !u.vis) continue;
                const int od = distance(nx, ny, u.x, u.y);
                if (od < 2600) score += (2600 - od) / 60.0;
            }
            if (score < best_score) { best_score = score; best = {mx, my}; }
        }
        if (best_score >= 1e99) return navigate(m, m.cols * m.cell / 2, m.rows * m.cell / 2, ax, ay);
        return {best.first, best.second, 0, ax, ay};
    }

    bot::Action decide(const bot::Match& m) {
        const auto& self = m.units[m.seat];
        for (const auto& u : m.units) {
            if (u.seat != m.seat && u.alive == 1 && u.vis) {
                last_x[u.seat] = u.x; last_y[u.seat] = u.y; last_t[u.seat] = m.t;
                last_vx[u.seat] = u.vx; last_vy[u.seat] = u.vy;
            }
        }

        const bot::Unit* target = nullptr;
        long long best_target_score = std::numeric_limits<long long>::max();
        for (const auto& u : m.units) {
            if (u.seat == m.seat || u.alive != 1 || !u.vis) continue;
            const long long d2 = sq(u.x - self.x) + sq(u.y - self.y);
            long long score = d2;
            if (u.seat == target_seat) score = score * 4 / 5;
            if (u.stagger_t > 0) score /= 2;
            score -= 4000LL * (250 - u.ap);
            if (score < best_target_score) { best_target_score = score; target = &u; }
        }
        target_seat = target ? target->seat : -1;

        // 威胁检测：普通弹线性外推；追踪导弹按当前距离/速度估算，因为它会拐弯
        int threat_id = -1, threat_time = INF;
        bool threat_is_missile = false;
        long long best_threat_metric = std::numeric_limits<long long>::max();
        for (const auto& p : m.entities) {
            if (p.owner == m.seat || p.kind == "PROX_MINE" || p.kind == "PRISM_WALL" ||
                p.kind == "DRONE_POD" || p.kind.find("BEACON") != std::string::npos) continue;
            const int speed2 = p.vx * p.vx + p.vy * p.vy;
            if (speed2 <= 0) continue;
            int ticks, closest;
            if (p.kind == "MISSILE") {
                // 实体快照有延迟：沿当前速度外推到本步，追踪弹只会更近
                const int snap_age = std::clamp(m.t - m.seen, 0, 8);
                const int ex = p.x + p.vx * snap_age, ey = p.y + p.vy * snap_age;
                closest = distance(self.x, self.y, ex, ey);
                const int spd = std::max(1, static_cast<int>(std::sqrt(static_cast<double>(speed2))));
                ticks = closest / spd;
            } else {
                const int rx = self.x - p.x, ry = self.y - p.y;
                const double time = -static_cast<double>(rx * p.vx + ry * p.vy) / speed2;
                if (time < -1 || time > 12) continue;
                closest = distance(self.x, self.y,
                    p.x + static_cast<int>(p.vx * std::max(0.0, time)),
                    p.y + static_cast<int>(p.vy * std::max(0.0, time)));
                ticks = static_cast<int>(std::ceil(std::max(0.0, time)));
            }
            const long long metric = closest + 150LL * ticks;
            const int range_limit = (p.kind == "MISSILE") ? 2800 : 1100;
            if (closest < range_limit && metric < best_threat_metric) {
                best_threat_metric = metric;
                threat_id = p.id; threat_time = ticks;
                threat_is_missile = (p.kind == "MISSILE");
            }
        }

        // 近身反制：有机体快速贴身时立即后撤，不和蓄力动作抢拍子
        const bot::Unit* brawler = nullptr;
        int brawler_d = INF;
        for (const auto& u : m.units) {
            if (u.seat == m.seat || u.alive != 1 || !u.vis) continue;
            const int d = distance(self.x, self.y, u.x, u.y);
            if (d > 1900) continue;
            const int rx = self.x - u.x, ry = self.y - u.y;
            const int rv = u.vx * rx + u.vy * ry;
            const int spd2 = sq(u.vx) + sq(u.vy);
            if (spd2 > 9000 && rv > 0 && d < brawler_d) { brawler = &u; brawler_d = d; }
        }
        if (brawler && self.qb_cd == 0 && self.attn >= 18) {
            const int dx = self.x - brawler->x, dy = self.y - brawler->y;
            const int mag = std::max(1, std::max(std::abs(dx), std::abs(dy)));
            const int lx = self.x + dx * 1100 / mag, ly = self.y + dy * 1100 / mag;
            if (point_safe(m, lx, ly, false)) return {0, 0, 3, dx, dy};
        }

        // 激光反制：带激光的敌机进入蓄力的前 4 步内立刻侧向急推，离开被锁定的方向
        const bot::Unit* rail_caster = nullptr;
        for (const auto& u : m.units) {
            if (u.seat == m.seat || u.alive != 1 || !u.vis) continue;
            if (u.mode != "CAST_LOCK" || u.ph > 4) continue;
            if (!has_weapon(m, u.seat, "RAIL_BEAM")) continue;
            const int d = distance(self.x, self.y, u.x, u.y);
            if (d > 14200) continue;
            if (!line_of_sight(m, u.x, u.y, self.x, self.y)) continue;
            if (!rail_caster || d < distance(self.x, self.y, rail_caster->x, rail_caster->y)) rail_caster = &u;
        }

        if (self.mode != "FREE") return {0, 0, 0, self.aimx, self.aimy};
        const int self_col = std::clamp(self.x / m.cell, 0, m.cols - 1);
        const int self_row = std::clamp(self.y / m.cell, 0, m.rows - 1);
        const bool evacuate = !cell_open(m, self_col, self_row, true) && cell_open(m, self_col, self_row, false);
        if (self.qb_cd == 0 && self.attn >= 18 &&
            (evacuate || !point_safe(m, self.x + self.vx * 4, self.y + self.vy * 4, false))) {
            int gx = m.cols * m.cell / 2, gy = m.rows * m.cell / 2;
            if (evacuate) {
                const int goal = nearest_safe_goal(m, self.x, self.y);
                if (goal >= 0) {
                    gx = (goal % m.cols) * m.cell + m.cell / 2;
                    gy = (goal / m.cols) * m.cell + m.cell / 2;
                }
            }
            const int dx = gx - self.x, dy = gy - self.y;
            const int mag = std::max(1, std::max(std::abs(dx), std::abs(dy)));
            const int lx = self.x + dx * 1100 / mag, ly = self.y + dy * 1100 / mag;
            if (point_safe(m, lx, ly, false)) return {0, 0, 3, dx, dy};
        }
        // 激光蓄力闪避优先于一切输出动作
        if (rail_caster && self.qb_cd == 0 && self.attn >= 18) {
            const int tx = self.x - rail_caster->x, ty = self.y - rail_caster->y;
            const int side = ((m.t + m.seat) & 1) ? 1 : -1;
            const int dx = -ty * side, dy = tx * side;
            const int mag = std::max(1, std::max(std::abs(dx), std::abs(dy)));
            const int lx = self.x + dx * 1100 / mag, ly = self.y + dy * 1100 / mag;
            if (point_safe(m, lx, ly, false)) return {0, 0, 3, dx, dy};
        }

        if (threat_id >= 0 && threat_time <= 6 && self.attn >= 20) {
            const auto& p = *std::find_if(m.entities.begin(), m.entities.end(), [&](const bot::Projectile& p) { return p.id == threat_id; });
            // 防失衡是下半场第一要务：低注意力时对任何来袭弹举盾，保住行动能力
            const bool worth_defending = self.ap <= 60 || self.attn <= 75 ||
                (p.kind != "PULSE_RIFLE" && p.kind != "REPLY_PULSE");
            if (!worth_defending) {
                // 重甲吃脉冲不换盾
            } else if (self.guard_cd == 0 && (threat_time <= 4 || (threat_is_missile && threat_time <= 5))) {
                return {0, 0, 4, p.x - self.x, p.y - self.y};
            }
            if (worth_defending && !threat_is_missile && self.qb_cd == 0 && self.attn >= 18) {
                const int side = ((m.t + m.seat) & 1) ? 1 : -1;
                const int dx = -p.vy * side, dy = p.vx * side;
                const int mag = std::max(1, std::max(std::abs(dx), std::abs(dy)));
                const int lx = self.x + dx * 1100 / mag, ly = self.y + dy * 1100 / mag;
                if (point_safe(m, lx, ly, false)) return {0, 0, 3, dx, dy};
            }
        }

        // 注意力枯竭（低于一次急推+蓄力的安全线）：停止输出，安全地拉开距离回注意力
        if (target && self.attn <= 22) {
            const int dx = self.x - target->x, dy = self.y - target->y;
            const int mag = std::max(1, std::max(std::abs(dx), std::abs(dy)));
            const int nx = self.x + dx * 800 / mag, ny = self.y + dy * 800 / mag;
            if (point_safe(m, nx, ny)) return {dx, dy, 0, dx, dy};
            return {0, 0, 0, dx, dy};
        }

        const bool can_fire = self.cast_cd == 0 && self.rech_cd == 0;
        const bool own_drone_alive = std::any_of(m.entities.begin(), m.entities.end(),
            [&](const bot::Projectile& p) { return p.kind == "DRONE_POD" && p.owner == m.seat; });

        if (target) {
            const int age = std::clamp(m.t - target->seen_t, 0, 8);
            const int raw_dx = target->x - self.x, raw_dy = target->y - self.y;
            const int d = distance(self.x, self.y, target->x, target->y);
            const int lead = std::clamp(age + d / 1150, 0, 12);
            const int px = target->x + target->vx * lead;
            const int py = target->y + target->vy * lead;
            int ax = px - self.x, ay = py - self.y;
            // 失衡目标进入刀程必砍：失衡直击 30+ 伤是全build里最赚的交换
            if (d < 1650 && self.melee_cd == 0 && self.attn >= 25 && target->stagger_t > 0) {
                return {raw_dx, raw_dy, 2, raw_dx, raw_dy};
            }
            bot::Action a = combat_move(m, *target, ax, ay);
            if (can_fire) {
                // 炮台：场上没有自家炮台且站位安全时补一座
                if (!own_drone_alive && (self.group_mask & (1 << SLOT_DRONE)) &&
                    self.attn >= 45 && m.t >= 30 && edge_risk(m, self.x, self.y) <= 6) {
                    a.act = 10 + SLOT_DRONE;
                    a.ax = raw_dx; a.ay = raw_dy;
                    return a;
                }
                const bool los = line_of_sight(m, self.x, self.y, target->x, target->y);
                // 激光主炮：蓄力 4 步站定；压低出手门槛保持每轮出手，火力 uptime 才是失衡战的根本
                const bool close_threat = [&]() {
                    for (const auto& u : m.units) {
                        if (u.seat == m.seat || u.alive != 1 || !u.vis || u.seat == target->seat) continue;
                        if (distance(self.x, self.y, u.x, u.y) < 2200) return true;
                    }
                    return false;
                }();
                if ((self.group_mask & (1 << SLOT_RAIL)) && los && self.attn >= 40 &&
                    d <= 13500 && !close_threat &&
                    !prism_blocked(m, self.x, self.y, target->x, target->y) &&
                    (target->stagger_t > 6 || d <= 11500)) {
                    const int rail_lead = std::clamp(age + 4 + d / 3000, 0, 12);
                    a.ax = target->x + target->vx * rail_lead - self.x;
                    a.ay = target->y + target->vy * rail_lead - self.y;
                    a.act = 10 + SLOT_RAIL;
                    return a;
                }
                // 追踪导弹：激光不合算时保持压制
                if ((self.group_mask & (1 << SLOT_MISSILE)) && self.attn >= 30 && d <= 13000 && los) {
                    a.act = 10 + SLOT_MISSILE;
                    return a;
                }
                // 本轮只剩炮台组且炮台在场：直接重整，不浪费注意力重复部署
                if (self.group_mask == (1 << SLOT_DRONE) && own_drone_alive && self.attn < 80) {
                    a.act = 5;
                    return a;
                }
            }
            return a;
        }

        // 无可见目标：先补炮台（它会在原地自动索敌），再主动巡逻而不是蹲在中央
        if (can_fire && !own_drone_alive && (self.group_mask & (1 << SLOT_DRONE)) &&
            self.attn >= 45 && m.t >= 30 && edge_risk(m, self.x, self.y) <= 6) {
            return {0, 0, 10 + SLOT_DRONE, self.aimx, self.aimy};
        }

        int gx = -1, gy = -1;
        int best_age = INF;
        for (size_t i = 0; i < m.units.size(); ++i) {
            if (static_cast<int>(i) == m.seat || m.units[i].alive == 0 || last_t[i] <= 0) continue;
            const int age = m.t - last_t[i];
            if (age < best_age) {
                best_age = age; gx = last_x[i] + last_vx[i] * std::min(age, 4);
                gy = last_y[i] + last_vy[i] * std::min(age, 4);
            }
        }
        if (gx < 0 || best_age > 140) {
            // 巡逻：轮流扫四个象限的安全点，提高重新接敌的概率
            const int w = m.cols * m.cell, h = m.rows * m.cell;
            static const int qx[] = {25, 75, 75, 25};
            static const int qy[] = {25, 25, 75, 75};
            const int leg = (m.t / 110) & 3;
            int bx = w / 2, by = h / 2;
            double best_d = 1e100;
            for (int k = 0; k < 4; ++k) {
                const int cand = (leg + k) & 3;
                const int px = w * qx[cand] / 100, py = h * qy[cand] / 100;
                if (!point_safe(m, px, py, true)) continue;
                const double dd = distance(self.x, self.y, px, py);
                if (dd < best_d) { best_d = dd; bx = px; by = py; }
            }
            gx = bx; gy = by;
        }
        return navigate(m, gx, gy, gx - self.x, gy - self.y);
    }
};
} // namespace

int main() {
    Driver driver;
    return bot::run([&](const bot::Match& match) { return driver.decide(match); });
}
