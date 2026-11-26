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

    bot::Action combat_move(const bot::Match& m, const bot::Unit& target, int ax, int ay) {
        const auto& self = m.units[m.seat];
        const int d = distance(self.x, self.y, target.x, target.y);
        if (d > 5400) return navigate(m, target.x, target.y, ax, ay);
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
            double score = std::abs(nd - 3900) / 100.0;
            if (d > 5400 && dir.first == 0 && dir.second == 0) score += 100;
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

        int threat_id = -1, threat_time = INF;
        long long best_threat_metric = std::numeric_limits<long long>::max();
        for (const auto& p : m.entities) {
            if (p.owner == m.seat || p.kind == "PROX_MINE" || p.kind == "PRISM_WALL" ||
                p.kind == "DRONE_POD" || p.kind.find("BEACON") != std::string::npos) continue;
            const int speed2 = p.vx * p.vx + p.vy * p.vy;
            if (speed2 <= 0) continue;
            const int rx = self.x - p.x, ry = self.y - p.y;
            const double time = -static_cast<double>(rx * p.vx + ry * p.vy) / speed2;
            if (time < -1 || time > 12) continue;
            const int closest = distance(self.x, self.y,
                p.x + static_cast<int>(p.vx * std::max(0.0, time)),
                p.y + static_cast<int>(p.vy * std::max(0.0, time)));
            const int ticks = static_cast<int>(std::ceil(std::max(0.0, time)));
            const long long metric = closest + 150LL * ticks;
            if (closest < 850 && metric < best_threat_metric) {
                best_threat_metric = metric;
                threat_id = p.id; threat_time = ticks;
            }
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
        if (threat_id >= 0 && threat_time <= 5 && self.attn >= 20) {
            const auto& p = *std::find_if(m.entities.begin(), m.entities.end(), [&](const bot::Projectile& p) { return p.id == threat_id; });
            const bool worth_defending = self.ap <= 60 ||
                (p.kind != "PULSE_RIFLE" && p.kind != "REPLY_PULSE");
            if (!worth_defending) {
                // Heavy armor can absorb a pulse; guarding it would suppress our own three groups.
            } else if (self.guard_cd == 0 && threat_time <= 4) return {0, 0, 4, p.x - self.x, p.y - self.y};
            if (worth_defending && self.qb_cd == 0 && self.attn >= 18) {
                const int side = ((m.t + m.seat) & 1) ? 1 : -1;
                const int dx = -p.vy * side, dy = p.vx * side;
                const int mag = std::max(1, std::max(std::abs(dx), std::abs(dy)));
                const int lx = self.x + dx * 1100 / mag, ly = self.y + dy * 1100 / mag;
                if (point_safe(m, lx, ly, false)) return {0, 0, 3, dx, dy};
            }
        }

        if (target) {
            const int age = std::clamp(m.t - target->seen_t, 0, 8);
            const int raw_dx = target->x - self.x, raw_dy = target->y - self.y;
            const int d = distance(self.x, self.y, target->x, target->y);
            const int lead = std::clamp(age + d / 1150, 0, 12);
            const int px = target->x + target->vx * lead;
            const int py = target->y + target->vy * lead;
            int ax = px - self.x, ay = py - self.y;
            if (d < 1500 && self.melee_cd == 0 && self.attn >= 25 &&
                (target->stagger_t > 4 || d < 1050)) {
                return {raw_dx, raw_dy, 2, raw_dx, raw_dy};
            }
            bot::Action a = combat_move(m, *target, ax, ay);
            if (self.cast_cd == 0 && self.rech_cd == 0 && self.attn >= 16 && d <= 8400 &&
                line_of_sight(m, self.x, self.y, target->x, target->y)) {
                a.act = 1;
            }
            return a;
        }

        int gx = m.cols * m.cell / 2, gy = m.rows * m.cell / 2;
        int best_age = INF;
        for (size_t i = 0; i < m.units.size(); ++i) {
            if (static_cast<int>(i) == m.seat || m.units[i].alive == 0 || last_t[i] <= 0) continue;
            const int age = m.t - last_t[i];
            if (age < best_age && age < 100) {
                best_age = age; gx = last_x[i] + last_vx[i] * std::min(age, 4);
                gy = last_y[i] + last_vy[i] * std::min(age, 4);
            }
        }
        return navigate(m, gx, gy, gx - self.x, gy - self.y);
    }
};
} // namespace

int main() {
    Driver driver;
    return bot::run([&](const bot::Match& match) { return driver.decide(match); });
}
