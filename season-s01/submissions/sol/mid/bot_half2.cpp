#include "m1_bot.hpp"

#include <cmath>
#include <limits>
#include <queue>

namespace {
using bot::Action;
using bot::Match;
using bot::Unit;

struct Vec {
    double x = 0, y = 0;
    Vec operator+(Vec b) const { return {x + b.x, y + b.y}; }
    Vec operator-(Vec b) const { return {x - b.x, y - b.y}; }
    Vec operator*(double s) const { return {x * s, y * s}; }
};

double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y; }
double length(Vec v) { return std::sqrt(dot(v, v)); }
Vec unit(Vec v) { const double n = length(v); return n > 0.01 ? v * (1 / n) : Vec{}; }
Vec pos(const Unit& u) { return {double(u.x), double(u.y)}; }
Vec vel(const Unit& u) { return {double(u.vx), double(u.vy)}; }
Vec turn(Vec v) { return {-v.y, v.x}; }
Vec limited(Vec v, double maximum) {
    const double n = length(v);
    return n > maximum ? v * (maximum / n) : v;
}

constexpr double far = 1e12;
constexpr double pi = 3.141592653589793;

struct Clearance {
    double floor = 5000, wall = 5000;
};

struct Track {
    int seen = -1000;
    Vec p, v, previous;
};

struct Bolt {
    Vec p, v;
    double radius, weight;
    bool blockable;
    bool homing = false;
    double blast = 0;
    int detonation_tick = 9;
    std::array<Vec, 7> path{};
};

struct Beam {
    Vec origin, axis;
    int tick;
};

struct Shot {
    double value = 0;
    Vec aim;
    int act = 0;
};

class Driver {
    std::array<Track, 4> tracks;
    std::vector<Clearance> grid;
    std::vector<Vec> route;
    std::vector<Bolt> bolts;
    std::vector<Beam> beams;
    int initial_group_mask = 0;
    int last_attack = -100;
    int planned_wave = -10;
    int last_plan = -100;
    int last_target = -2;
    int route_index = 0;
    int orbit = 1;
    int last_visible = 0;

    static int waveAt(const Match& m, int t) {
        return t < m.shrink_start ? -1 : std::min(5, (t - m.shrink_start) / m.shrink_every);
    }

    static int expiry(const Match& m, int x, int y) {
        const char wave = m.waves[y][x];
        return wave == '.' ? 100000 : m.shrink_start + (wave - '0') * m.shrink_every;
    }

    static char tile(const Match& m, Vec p) {
        if (p.x < 0 || p.y < 0 || p.x >= m.cols * m.cell || p.y >= m.rows * m.cell) return '~';
        return m.terrain[int(p.y) / m.cell][int(p.x) / m.cell];
    }

    static Clearance clearance(const Match& m, Vec p, int wave, double radius) {
        const double width = m.cols * m.cell, height = m.rows * m.cell;
        Clearance result{std::max(0.0, std::min({radius, p.x, p.y, width - p.x, height - p.y})), radius};
        const int left = std::max(0, int(std::floor((p.x - radius) / m.cell)));
        const int right = std::min(m.cols - 1, int((p.x + radius) / m.cell));
        const int top = std::max(0, int(std::floor((p.y - radius) / m.cell)));
        const int bottom = std::min(m.rows - 1, int((p.y + radius) / m.cell));
        double floor2 = result.floor * result.floor, wall2 = radius * radius;
        for (int y = top; y <= bottom; ++y) {
            for (int x = left; x <= right; ++x) {
                const char ground = m.terrain[y][x], collapse = m.waves[y][x];
                const bool pit = ground == '~' || (collapse != '.' && collapse - '0' <= wave);
                if (!pit && ground != '#') continue;
                const double dx = p.x - std::clamp(p.x, double(x * m.cell), double((x + 1) * m.cell));
                const double dy = p.y - std::clamp(p.y, double(y * m.cell), double((y + 1) * m.cell));
                if (pit) floor2 = std::min(floor2, dx * dx + dy * dy);
                if (ground == '#') wall2 = std::min(wall2, dx * dx + dy * dy);
            }
        }
        return {std::sqrt(floor2), std::sqrt(wall2)};
    }

    static bool sight(const Match& m, Vec a, Vec b) {
        const double distance = length(b - a);
        const int pieces = std::max(1, int(std::ceil(distance / std::max(1, std::min(190, m.cell / 3)))));
        for (int i = 1; i <= pieces; ++i) {
            if (tile(m, a + (b - a) * (double(i) / pieces)) == '#') return false;
        }
        return true;
    }

    // Shells can clip a wall even when the centerline is clear.
    static bool rocketMuzzleClear(const Match& m, Vec origin, Vec aim, double safe_distance) {
        const Vec axis = unit(aim);
        for (double distance = 0; distance <= safe_distance + 100; distance += 105) {
            if (clearance(m, origin + axis * distance, m.wave, 275).wall < 255) return false;
        }
        return true;
    }

    static double speed(const Match& m) {
        return m.loadouts[m.seat].frame_id == "LIGHT_FRAME" ? 440.0 : 330.0;
    }

    static Vec center(const Match& m, int i) {
        return {(i % m.cols + 0.5) * m.cell, (i / m.cols + 0.5) * m.cell};
    }

    void remember(const Match& m) {
        for (const auto& u : m.units) {
            if (u.seat == m.seat) continue;
            auto& track = tracks[u.seat];
            if (u.alive == 0) track = Track{};
            if (u.alive != 1 || u.vis != 1 || u.seen_t <= track.seen) continue;
            if (track.seen < u.seen_t - 5) track.previous = vel(u);
            else track.previous = track.previous * .55 + track.v * .45;
            track.seen = u.seen_t;
            track.p = pos(u);
            track.v = vel(u);
        }
    }

    Vec forecast(const Match& m, const Unit& u, double ticks) const {
        const Track& track = tracks[u.seat];
        const double horizon = std::clamp(m.t - u.seen_t + ticks, 0.0, 27.0);
        Vec v = limited(vel(u) * .82 + track.previous * .18, 475);
        if (u.mode == "STAGGER" || u.mode == "CAST_LOCK" || u.mode == "MELEE" || u.mode == "QB") {
            const double drift = u.mode == "QB" ? 2.0 : 1.2;
            v = v * std::min(1.0, drift / std::max(1.0, horizon));
        }
        Vec p = pos(u);
        const int steps = std::max(1, int(std::ceil(horizon / 2)));
        const Vec shift = v * (horizon / steps);
        for (int i = 0; i < steps; ++i) {
            const Vec next = p + shift;
            if (clearance(m, next, m.wave, 450).wall < 365) break;
            if (clearance(m, next, m.wave, 450).floor < 150) break;
            p = next;
        }
        return p;
    }

    const Unit* target(const Match& m, const Unit& self) const {
        const Unit* best = nullptr;
        double best_score = -far;
        for (const auto& u : m.units) {
            if (u.seat == m.seat || u.alive != 1 || u.vis != 1) continue;
            const double distance = length(pos(u) - pos(self));
            double score = -distance + (sight(m, pos(self), pos(u)) ? 3600 : 0);
            if (m.units.size() == 4) {
                score += (250 - u.ap) * 13 + (u.ap <= 23 ? 1850 : 0);
                if (last_target == u.seat) score += 690;
                if (dot(unit(Vec{double(u.aimx),double(u.aimy)}),unit(pos(self) - pos(u))) < .60) score += 400;
            }
            if (u.stagger_t > 5) score += 520;
            if (score > best_score) {
                best = &u;
                best_score = score;
            }
        }
        return best;
    }

    bool lane(const Match& m, Vec a, Vec b, int wave) const {
        const int pieces = std::max(1, int(std::ceil(length(b - a) / 220)));
        for (int i = 1; i <= pieces; ++i) {
            const Clearance c = clearance(m, a + (b - a) * (double(i) / pieces), wave, 680);
            if (c.floor < 510 || c.wall < 405) return false;
        }
        return true;
    }

    void plan(const Match& m, const Unit& self, const Unit* enemy, int wave) {
        last_plan = m.t;
        last_target = enemy ? enemy->seat : -1;
        const int n = m.cols * m.rows;
        if (planned_wave != wave) {
            planned_wave = wave;
            grid.resize(n);
            for (int i = 0; i < n; ++i) grid[i] = clearance(m, center(m, i), wave, 2300);
        }
        const auto pass = [&](int i) { return grid[i].floor >= 430 && grid[i].wall >= 400; };
        const Vec here = pos(self);
        int begin = -1;
        double near = far;
        for (int i = 0; i < n; ++i) {
            if (!pass(i)) continue;
            const double distance = length(center(m, i) - here);
            if (distance < near && sight(m, here, center(m, i))) {
                begin = i;
                near = distance;
            }
        }
        route.clear();
        route_index = 0;
        if (begin < 0) return;
        // Exclude waypoints whose floor would collapse before arrival.
        std::vector<double> costs(n, far);
        std::vector<int> parents(n, -1);
        using Node = std::pair<double, int>;
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
        costs[begin] = 0;
        open.push({0, begin});
        while (!open.empty()) {
            const auto [cost, i] = open.top();
            open.pop();
            if (cost != costs[i]) continue;
            const int x = i % m.cols, y = i / m.cols;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    if (x + dx < 0 || x + dx >= m.cols || y + dy < 0 || y + dy >= m.rows) continue;
                    const int j = i + dy * m.cols + dx;
                    if (!pass(j) || (dx && dy && (!pass(i + dx) || !pass(i + dy * m.cols)))) continue;
                    const double low_floor = std::max(0.0, (1050 - grid[j].floor) / 650);
                    const double weight = m.cell * (dx && dy ? 1.414 : 1) * (1 + .38 * low_floor);
                    const double candidate = cost + weight;
                    if (candidate >= costs[j] || expiry(m, x + dx, y + dy) < m.t + candidate / 275 + 3) continue;
                    costs[j] = candidate;
                    parents[j] = i;
                    open.push({candidate, j});
                }
            }
        }

        Vec seek{m.cols * m.cell * .5, m.rows * m.cell * .5};
        int newest = -1;
        if (enemy) seek = forecast(m, *enemy, 6);
        else {
            for (int i = 0; i < int(m.units.size()); ++i) {
                if (tracks[i].seen <= newest || m.t - tracks[i].seen > 95) continue;
                newest = tracks[i].seen;
                seek = tracks[i].p;
            }
        }
        const bool combat = enemy != nullptr;
        const bool ffa = m.units.size() == 4;
        const bool push = combat && self.attn > 42 && (enemy->stagger_t > 12 || enemy->ap < 26);
        double ideal = push ? 2600 : (ffa ? 4650 : 5750);
        bool enemy_rocket = false;
        if (enemy) {
            const auto& parts = m.loadouts[enemy->seat].slots;
            const auto& ours = m.loadouts[m.seat].slots;
            const bool own_long = std::find(ours.begin(), ours.end(), "RAIL_BEAM") != ours.end()
                               || std::find(ours.begin(), ours.end(), "MISSILE") != ours.end();
            enemy_rocket = std::find(parts.begin(), parts.end(), "BAZOOKA") != parts.end();
            const bool enemy_rail = std::find(parts.begin(), parts.end(), "RAIL_BEAM") != parts.end();
            const bool enemy_close = std::count(parts.begin(), parts.end(), "PULSE_RIFLE") >= 2
                || std::find(parts.begin(), parts.end(), "SHOTGUN_PELLET") != parts.end();
            if (!ffa && !push && enemy_close && !enemy_rail && own_long) ideal = 7950;
            if (!ffa && !push && enemy_rocket) ideal = 6650;
            if (self.attn < 48) ideal += 800;
            if (!ffa && self.ap > enemy->ap + 38) ideal += 650;
            if (!ffa && m.t >= m.shrink_start) {
                const double lead = std::clamp((self.ap - enemy->ap) * 29.0, -1450.0, 1200.0);
                ideal += lead - 500;
            }
        }
        std::vector<Node> destinations;
        destinations.reserve(n);
        for (int i = 0; i < n; ++i) {
            if (costs[i] == far) continue;
            const Vec p = center(m, i);
            const int remaining = expiry(m, i % m.cols, i / m.cols) - m.t - int(costs[i] / 285);
            const double floor_margin = enemy_rocket ? 2150 : 1550;
            const double low_floor = std::max(0.0, (floor_margin - grid[i].floor) / 1050);
            double score = .35 * costs[i] + 2200 * low_floor * low_floor;
            if (remaining < 75) score += (75 - remaining) * 82;
            if (remaining < 165) score += (165 - remaining) * 12;
            const double distance = length(p - seek);
            if (combat) {
                score += std::abs(distance - ideal) * (distance < ideal ? .97 : .86);
                if (enemy_rocket && grid[i].floor < 2130 && distance < 15000) {
                    const Vec setback = p + unit(p - seek) * 1380;
                    const int col = int(std::floor(setback.x / m.cell));
                    const int row = int(std::floor(setback.y / m.cell));
                    if (col < 0 || col >= m.cols || row < 0 || row >= m.rows || grid[row * m.cols + col].floor < 520) {
                        score += 1450;
                    }
                }
                if (ffa) {
                    for (const auto& u : m.units) {
                        if (u.seat == self.seat || u.seat == enemy->seat || u.alive != 1 || u.vis != 1) continue;
                        score += .65 * std::max(0.0, 5000 - length(p - pos(u)));
                    }
                }
            } else {
                if (m.t - last_visible > 55 && (ffa || self.ap < 190)) {
                    const double phase = ((m.t / 53 + m.seat * 3) % 8) * pi / 4;
                    const Vec search = seek + Vec{std::cos(phase), std::sin(phase)} * 3100;
                    score += .80 * length(p - search);
                } else {
                    score += .69 * distance;
                }
            }
            if (tile(m, p) == '*') score -= 1070 + (100 - self.attn) * 14;
            destinations.emplace_back(score, i);
        }
        if (destinations.empty()) return;
        const int considered = std::min(30, int(destinations.size()));
        std::partial_sort(destinations.begin(), destinations.begin() + considered, destinations.end());
        int goal = destinations.front().second;
        double best = far;
        for (int k = 0; k < considered; ++k) {
            const auto [cost, index] = destinations[k];
            const double score = cost + (combat && !sight(m, center(m, index), seek) ? 2350 : 0);
            if (score < best) {
                goal = index;
                best = score;
            }
        }
        for (int i = goal; i != -1; i = parents[i]) route.push_back(center(m, i));
        std::reverse(route.begin(), route.end());
    }

    Vec waypoint(const Match& m, const Unit& self, int wave) {
        const Vec here = pos(self);
        if (route.empty()) return here;
        for (int i = route_index; i < int(route.size()); ++i) {
            if (length(route[i] - here) < 430 && i + 1 < int(route.size())) route_index = i + 1;
        }
        Vec next = route[route_index];
        for (int i = route_index + 1; i < int(route.size()) && i <= route_index + 8; ++i) {
            if (length(route[i] - here) > 3200 || !lane(m, here, route[i], wave)) break;
            next = route[i];
        }
        return next;
    }

    void collectBolts(const Match& m, const Unit& self) {
        const Vec here = pos(self);
        bolts.clear();
        for (const auto& p : m.entities) {
            if (p.owner == m.seat && p.kind == "BAZOOKA") {
                if (length(here - Vec{double(p.x), double(p.y)}) < 5100) {
                    bolts.push_back({{double(p.x), double(p.y)}, {double(p.vx), double(p.vy)},
                                     (p.flags & 4) ? 2500.0 : 1700.0, 530, false});
                }
                continue;
            }
            if (p.owner == m.seat || p.kind == "PRISM_WALL" || p.kind == "PHASE_ANCHOR"
                || p.kind == "DRONE_POD" || p.kind == "RECON_BEACON" || p.kind == "RETURN_BEACON") continue;
            const Vec v{double(p.vx), double(p.vy)};
            const bool rocket = p.kind == "BAZOOKA";
            const bool stationary = length(v) < 2;
            const Vec base{double(p.x), double(p.y)};
            const Vec estimate = base + v * std::clamp(m.t - m.seen, 0, 8);
            if (length(here - estimate) > 8000 || !sight(m, base, estimate)) continue;
            if (!stationary && dot(here - estimate, v) < -length(v) * 1200) continue;
            const double radius = std::max(450, p.r + 400);
            double weight = 440;
            if (p.kind == "MISSILE") weight = (p.flags & 4) ? 1500 : 980;
            if (p.kind == "REPLY_PULSE") weight = 650;
            if (rocket) weight = (p.flags & 4) ? 2600 : 1750;
            if (stationary) weight = 720;
            bolts.push_back({estimate, v, radius, weight, !stationary});
            auto& bolt = bolts.back();
            bolt.homing = p.kind == "MISSILE";
            if (rocket) bolt.blast = (p.flags & 4) ? 2480 : 1680;
        }
        for (auto& bolt : bolts) {
            bolt.path[0] = bolt.p;
            Vec velocity = bolt.v;
            for (int tick = 1; tick <= 6; ++tick) {
                const Vec start = bolt.path[tick - 1];
                if (bolt.homing) {
                    const Vec toward = here + vel(self) * (tick * .65) - start;
                    const double cross = dot(toward, turn(velocity));
                    if (dot(toward, velocity) > 0 && std::abs(cross) > .056 * dot(toward, velocity)) {
                        velocity = velocity * .99848 + turn(velocity) * (cross > 0 ? .0551 : -.0551);
                    } else if (dot(toward, velocity) > 0) {
                        velocity = unit(toward) * length(velocity);
                    }
                }
                bolt.path[tick] = start + velocity;
                if (bolt.blast && tick < bolt.detonation_tick &&
                    clearance(m, bolt.path[tick], m.wave, 250).wall < bolt.radius - 400) {
                    bolt.detonation_tick = tick;
                }
            }
        }
    }

    void collectBeams(const Match& m, const Unit& self) {
        beams.clear();
        for (const auto& u : m.units) {
            if (u.seat == self.seat || u.alive != 1 || u.vis != 1 || u.mode != "CAST_LOCK" || u.ph > 4) continue;
            const auto& parts = m.loadouts[u.seat].slots;
            const Vec offset = pos(self) - pos(u);
            const Vec axis = unit(Vec{double(u.aimx), double(u.aimy)});
            if (length(offset) > 14500 || dot(offset, axis) < 0 || !sight(m, pos(u), pos(self))) continue;
            if (std::find(parts.begin(), parts.end(), "RAIL_BEAM") == parts.end()) continue;
            const int tick = std::clamp(5 - u.ph - (m.t - u.seen_t), 1, 4);
            beams.push_back({pos(u), axis, tick});
        }
    }

    double pinnedRisk(const Unit& self) const {
        const Vec here = pos(self);
        double risk = 0;
        for (const auto& beam : beams) {
            if (std::abs(dot(here - beam.origin, turn(beam.axis))) < 650) risk += 33;
        }
        for (const auto& b : bolts) {
            if (!b.blockable) continue;
            for (int k = 1; k <= 6; ++k) {
                const double distance = length(b.path[k] - here);
                if (b.blast && ((k == b.detonation_tick && distance < b.blast) ||
                    (k < b.detonation_tick && distance < b.radius + 190))) {
                    risk += 45;
                    break;
                }
                if (k < b.detonation_tick && distance < b.radius + 105) {
                    risk += b.homing ? 17 : 13;
                    break;
                }
            }
        }
        return risk;
    }

    Vec movement(const Match& m, const Unit& self, const Unit* enemy, int wave) {
        const Vec here = pos(self);
        const Vec goal = waypoint(m, self, wave);
        const Vec toward = goal - here;
        const double distance = length(toward);
        Vec wanted = unit(toward) * std::clamp(distance / 850.0, 0.0, 1.0);
        if (enemy) {
            const Vec delta = forecast(m, *enemy, 2) - here;
            const double range = length(delta);
            if (range < 11100 && sight(m, here, here + delta)) {
                if (m.t % 17 == 0) {
                    const Vec drift = turn(unit(delta)) * 900;
                    orbit = clearance(m, here + drift, wave, 1500).floor
                        >= clearance(m, here - drift, wave, 1500).floor ? 1 : -1;
                }
                if (range > 2600 && length(wanted) > .08) {
                    wanted = wanted + turn(unit(delta)) * (.42 * orbit);
                }
                const bool danger = enemy->melee_cd < 4 && enemy->stagger_t < 3;
                if (range < 3520 && danger && enemy->mode != "CAST_LOCK") {
                    wanted = wanted - unit(delta) * (range < 2550 ? 1.2 : .65);
                }
            }
        }
        wanted = limited(wanted, 1.0);
        collectBolts(m, self);
        collectBeams(m, self);
        const Clearance now = clearance(m, here, wave, 2100);
        Vec enemy_position, enemy_aim;
        double swing = 0;
        if (enemy && enemy->stagger_t < 4) {
            enemy_position = forecast(m, *enemy, 2);
            enemy_aim = unit({double(enemy->aimx), double(enemy->aimy)});
            if (enemy->mode == "MELEE" && enemy->ph < 8) swing = 4000;
            else if (enemy->melee_cd < 3 && enemy->attn >= 25) swing = 740;
            if (length(enemy_position - here) > 4400) swing = 0;

        }
        // Preview six ticks of inertia for each available steering direction.
        const double threat_scale = self.attn < 55 ? 3.25 : 2.05;
        const bool is_light = speed(m) > 400;
        const double maximum = speed(m) * (self.slow_t > 0 ? .56 : 1.0) * (self.mode == "GUARD" ? .5 : 1);
        const double accel = is_light ? 440 : 110;
        Vec best;
        double best_score = -far;
        for (int i = 0; i <= 16; ++i) {
            const Vec dir = i == 16 ? Vec{} : Vec{std::cos(i * pi / 8), std::sin(i * pi / 8)};
            Vec v = vel(self), p = here;
            double score = 0;
            std::array<double, 60> danger{};
            double melee_risk = 0;
            for (int k = 1; k <= 6; ++k) {
                v = v + limited(dir * maximum - v, accel);
                p = p + v;
                const auto c = clearance(m, p, wave, 1800);
                if (c.floor < 380) score -= 5300 + (380 - c.floor) * 14;
                else if (c.floor < 1150) {
                    const double penalty = (1150 - c.floor) / 800;
                    score -= 230 * penalty * penalty;
                }
                if (c.wall < 395) score -= 1200 + (395 - c.wall) * 4;
                if (swing > 0) {
                    const Vec offset = p - enemy_position;
                    const double d = length(offset);
                    const double front = dot(offset, enemy_aim);
                    if (front > d * .18) {
                        melee_risk = std::max(melee_risk, swing * std::clamp((3230 - d) / 1250, 0.0, 1.0));
                    }
                }
                for (const auto& beam : beams) {
                    if (k != beam.tick) continue;
                    const Vec offset = p - beam.origin;
                    const double lateral = std::abs(dot(offset, turn(beam.axis)));
                    if (dot(offset, beam.axis) > 0) score -= 3250 * std::max(0.0, 1 - lateral / 925);
                }
                for (size_t j = 0; j < bolts.size(); ++j) {
                    const auto& b = bolts[j];
                    if (k > b.detonation_tick) continue;
                    const double distance_to_bolt = length(p - b.path[k]);
                    const double radius = k == b.detonation_tick ? b.blast : b.radius;
                    const double miss = std::clamp((radius + 360 - distance_to_bolt) / 570, 0.0, 1.0);
                    double cost = miss * b.weight;
                    if (b.blast && cost > 5 && c.floor < 1800) {
                        const Vec shove = p + unit(p - b.path[k - 1]) * (b.blast > 2000 ? 1400 : 950);
                        if (clearance(m, shove, wave, 470).floor < 350) cost *= 2.6;
                    }
                    danger[j] = std::max(danger[j], cost);
                }
            }
            for (size_t j = 0; j < bolts.size(); ++j) score -= danger[j] * threat_scale;
            score -= melee_risk;
            score += dot(p - here, wanted) * 1.05;
            if (now.floor < 1050) score += 2.8 * (clearance(m, p, wave, 1700).floor - now.floor);
            if (tile(m, here) == '*' && tile(m, p) == '*') score += 420 + (100 - self.attn) * 14.0;
            if (distance > 500) score += .20 * (distance - length(goal - p));
            if (tile(m, p) == '*' && self.attn < 90) score += 245;
            if (score > best_score) {
                best = dir;
                best_score = score;
            }
        }
        return best;
    }

    static bool prismBlocks(const Match& m, Vec origin, Vec aim) {
        const Vec axis = unit(aim);
        const double range = length(aim);
        for (const auto& p : m.entities) {
            if (p.kind != "PRISM_WALL") continue;
            const Vec offset = Vec{double(p.x), double(p.y)} - origin;
            const double along = dot(offset, axis);
            if (along > 0 && along < range && std::abs(dot(offset, turn(axis))) < std::max(360, p.r)) return true;
        }
        return false;
    }

    Shot offense(const Match& m, const Unit& self) const {
        const auto& loadout = m.loadouts[m.seat];
        const Vec here = pos(self);
        Shot best;
        const double incoming = pinnedRisk(self);
        const bool kv = loadout.os[1] == "KV_COMPRESS" || loadout.os[0] == "KV_COMPRESS";
        const bool whip = loadout.melee_id == "LASER_WHIP";
        const bool selective = loadout.os[0] == "FIRE_CONTROL" || loadout.os[1] == "FIRE_CONTROL";
        const bool drone_alive = std::any_of(m.entities.begin(), m.entities.end(), [&](const auto& p) {
            return p.owner == m.seat && p.kind == "DRONE_POD";
        });
        for (const auto& u : m.units) {
            if (u.seat == self.seat || u.alive != 1 || u.vis != 1) continue;
            const Vec observed = pos(u) - here;
            const double distance = length(observed);
            const bool stagger = u.stagger_t > m.t - u.seen_t + 6;
            const double kill = u.ap <= 20 ? 22 : (u.ap <= 45 ? 5 : 0);
            if (self.melee_cd == 0 && self.attn >= 27 && distance < 3300) {
                const Vec aim = forecast(m, u, whip ? 5.6 : 7) - here;
                const double range = length(aim);
                const double sweep = whip ? 0 : 1220;
                const Clearance c = clearance(m, here + unit(aim) * (sweep + 300), waveAt(m, m.t + 29), 1500);
                if (range < (whip ? 2500 : (stagger ? 2700 : 2370)) && c.floor >= 780 && c.wall >= 415
                    && sight(m, here, here + aim)) {
                    const double value = (whip ? 52 : 60) + kill + (stagger ? 38 : 0) - range / 190.0;
                    if (value > best.value) best = {value, aim, 2};
                }
            }
            if (self.cast_cd || self.rech_cd) continue;
            for (int i = 0; i < loadout.cap; ++i) {
                if (!(self.group_mask & (1 << i)) || (!selective && i != self.pc)) continue;
                const int extra = i == self.pc ? 0 : 4;
                const std::string& kind = loadout.slots[i];
                const std::string next = i + 1 < loadout.cap ? loadout.slots[i + 1] : "";
                const bool impact = next == "HIGH_IMPACT", fast = next == "HIGH_VEL";
                const bool twin = next == "DUAL_SALVO" && i + 2 < loadout.cap && loadout.slots[i + 2] == "MISSILE";
                const int prop = impact ? 10 : (fast ? 6 : (twin ? 20 : 0));
                int fee = 0, cast = 0;
                double value = 0, hit_time = 0;
                if (kind == "RAIL_BEAM") {
                    fee = 26; cast = 4; hit_time = 4.8;
                    if (distance < 13100) {
                        value = 73 - distance / 875.0 + (impact ? 10 : 0);
                        if (u.attn < (impact ? 47 : 31)) value += 14;
                        if (u.mode == "GUARD" || u.mode == "STAGGER" || u.mode == "CAST_LOCK") value += 9;
                        if (!stagger && u.mode == "FREE" && length(vel(u) - tracks[u.seat].previous) > 270) value -= 14;
                    }
                } else if (kind == "BAZOOKA") {
                    fee = 18; cast = 3;
                    hit_time = cast + 1 + std::max(0.0, distance - 400) / (impact ? 390 : (fast ? 754 : 520));
                    if (distance >= (impact ? 4000 : 3100) && distance < (impact ? 9300 : 11200)) {
                        const Clearance floor = clearance(m, pos(u), m.wave, 2800);
                        const double edge = std::max(0.0, (2500 - floor.floor) / 85);
                        value = 54 - distance / 275.0 + edge * (impact ? 1.2 : .65);
                    }
                } else if (kind == "MISSILE") {
                    fee = 12;
                    const double missile_speed = impact ? 420 : (fast ? 812 : 560);
                    hit_time = std::min(16.0, .72 * std::max(0.0, distance - 400) / missile_speed);
                    if (distance < (fast ? 14700 : 12400)) {
                        value = 58 - distance / 1080.0 + (impact ? 6 : 0) + (twin ? 11 : 0);
                        if (self.attn < 60 && !impact && !twin) value += 5;
                        if (u.attn < (impact ? 34 : 19)) value += 9;
                    }
                } else if (kind == "PULSE_RIFLE") {
                    fee = 6;
                    hit_time = std::max(0.0, distance - 390) / (fast ? 1522 : (impact ? 788 : 1050));
                    if (distance < (fast ? 10900 : 8150)) value = 49 - distance / 780.0 + (impact ? 9 : 0);
                } else if (kind == "SHOTGUN_PELLET") {
                    fee = 14;
                    hit_time = std::max(0.0, distance - 700) / (fast ? 1450 : 1000);
                    if (distance < 4300) value = 47 - distance / 185.0;
                } else if (kind == "DRONE_POD") {
                    fee = 24;
                    if (!drone_alive && distance > 3000 && distance < 8300) value = 74 - distance / 830.0;
                } else continue;
                fee += prop;
                if (kv) fee -= fee * 15 / 100;
                fee += extra;
                const int reserve = cast ? (m.units.size() == 4 ? 29 : 24) : 15;
                if (value <= 0 || self.attn < fee + reserve) continue;
                if (cast && !stagger && incoming > 12) {
                    const bool lethal = kind == "RAIL_BEAM" && u.ap <= 17;
                    if (incoming >= 38 && !lethal) continue;
                    if (self.attn - fee < incoming + 15 && !lethal) continue;
                    value -= incoming * .7;
                }
                if (cast && clearance(m, here + vel(self), waveAt(m, m.t + 37), 1100).floor < 710) continue;
                Vec aim = forecast(m, u, hit_time) - here;
                if (kind == "BAZOOKA") {
                    // Recompute flight time from the predicted intercept distance.
                    const double projectile_speed = impact ? 390 : (fast ? 754 : 520);
                    for (int refine = 0; refine < 2; ++refine) {
                        hit_time = cast + 1 + std::max(0.0, length(aim) - 400) / projectile_speed;
                        aim = forecast(m, u, hit_time) - here;
                    }
                    const double lateral = std::abs(dot(vel(u) - tracks[u.seat].previous, turn(unit(aim))));
                    if (hit_time > 27 || (hit_time > 20 && lateral > 160)) continue;
                }
                if (!sight(m, here, here + aim) || prismBlocks(m, here, aim)) continue;
                if (u.guard_t > hit_time && kind != "RAIL_BEAM"
                    && dot(unit(Vec{double(u.aimx), double(u.aimy)}),unit(here - pos(u))) > .60) value -= 31;
                if (cast && distance < 2450 && !stagger && u.melee_cd < 4 && u.attn >= 25) value -= 28;
                if (cast && self.attn < fee + 39) value -= 11;
                if (cast && u.mode == "CAST_LOCK" && u.ph < 5 && !stagger
                    && dot(unit(Vec{double(u.aimx), double(u.aimy)}),unit(here - pos(u))) > .98) value -= 21;
                if (kind == "BAZOOKA") {
                    const double safe_distance = impact ? 3750 : 2950;
                    if (length(aim) < safe_distance + 350 || !rocketMuzzleClear(m, here, aim, safe_distance)) continue;
                }
                if (stagger) value += 8;
                if (kind == "RAIL_BEAM") value += kill;
                else value += kill * .38;
                if (i == self.pc) value += 5;
                if (value > best.value) best = {value, aim, i == self.pc ? 1 : 10 + i};
            }
        }
        for (const auto& p : m.entities) {
            if (p.owner == m.seat || p.kind != "DRONE_POD" || p.age > 55) continue;
            const Vec aim = Vec{double(p.x), double(p.y)} - here;
            const double distance = length(aim);
            if (distance > 10100 || !sight(m, here, here + aim) || prismBlocks(m, here, aim)) continue;
            if (whip && self.melee_cd == 0 && self.attn >= 27 && distance < 2470
                && clearance(m, here, waveAt(m, m.t + 30), 1000).floor > 690 && best.value < 63) {
                best = {63, aim, 2};
            }
            if (self.cast_cd || self.rech_cd || incoming >= 30) continue;
            if (clearance(m, here, waveAt(m, m.t + 37), 1100).floor < 740) continue;
            for (int i = 0; i < loadout.cap; ++i) {
                if (loadout.slots[i] != "RAIL_BEAM" || !(self.group_mask & (1 << i)) ||
                    (!selective && i != self.pc)) continue;
                const int fee = 26 + (i + 1 < loadout.cap && loadout.slots[i + 1] == "HIGH_IMPACT" ? 10 : 0);
                const int cost = fee - (kv ? fee * 15 / 100 : 0) + (i == self.pc ? 0 : 4);
                if (self.attn < cost + 28) continue;
                const double value = 70 - p.age * .43 - distance / 1900.0 - incoming * .4;
                if (value > best.value) best = {value, aim, i == self.pc ? 1 : (10 + i)};
            }
        }
        return best;
    }

    Shot defense(const Match& m, const Unit& self, Vec move) const {
        if (self.guard_cd != 0 || self.attn < 12) return {};
        const Vec here = pos(self);
        Shot best;
        for (const auto& b : bolts) {
            if (!b.blockable || !sight(m, b.p, here)) continue;
            const Vec rel = b.p - here;
            const Vec relative_v = b.v - (vel(self) * .55 + move * (speed(m) * .23));
            double t = -dot(rel, relative_v) / std::max(1.0, dot(relative_v, relative_v));
            bool direct = t >= .75 && t <= 4.6 && length(rel + relative_v * t) <= b.radius + 120;
            if (b.homing) {
                const Vec movement = vel(self) * .55 + move * (speed(m) * .22);
                for (int k = 2; k <= 4 && !direct; ++k) {
                    if (length(b.path[k] - here - movement * k) <= b.radius + 100) {
                        t = k;
                        direct = true;
                    }
                }
            }
            if (!direct || t > b.detonation_tick) continue;
            const Vec face = (unit(b.v) * -.72 + unit(rel) * .28) * 1000;
            const double value = 50 + b.weight / 14 + (self.attn < 72 ? 18 : 0) - 2 * t;
            if (value > best.value) best = {value, length(face) > 80 ? face : rel, 4};
        }
        return best;
    }

public:
    Action decide(const Match& m) {
        const Unit& self = m.units[m.seat];
        if (self.alive != 1) return {};
        remember(m);
        if (m.t == 0 || initial_group_mask == 0) initial_group_mask = self.group_mask;
        if (self.mode != "FREE" && self.mode != "GUARD") return {};
        const Unit* enemy = target(m, self);
        if (enemy) last_visible = m.t;
        const int wave = std::max(m.wave, waveAt(m, m.t + 11));
        const bool changed_target = (enemy ? enemy->seat : -1) != last_target;
        if (m.t - last_plan >= 9 || wave != planned_wave || (changed_target && m.t - last_plan >= 3)) {
            plan(m, self, enemy, wave);
        }
        const Vec move = movement(m, self, enemy, wave);
        const Vec here = pos(self);
        Shot act{0, enemy ? forecast(m, *enemy, 1) - here : move, 0};
        if (self.mode == "FREE") {
            const Shot fire = offense(m, self);
            const Shot shield = defense(m, self, move);
            if (fire.value > 15) act = fire;
            if (shield.value > act.value) act = shield;
            if (act.act != 4 && (self.qb_cd == 0 || self.qb_chain_t > 0) && self.attn >= 24 && length(move) > .9) {
                const auto footing = clearance(m, here, wave, 1400);
                const auto landing = clearance(m, here + move * 1100, wave, 1500);
                bool escape_melee = false;
                if (enemy && enemy->mode == "MELEE" && enemy->ph <= 6 && enemy->ph >= 2) {
                    const Vec from_enemy = here - pos(*enemy);
                    const Vec blade = unit({double(enemy->aimx), double(enemy->aimy)});
                    const Vec after = from_enemy + move * 1100;
                    escape_melee = length(from_enemy) < 3000 && dot(unit(from_enemy), blade) > .5
                        && (length(after) > 3200 || dot(unit(after), blade) < .38);
                }
                const bool escape_edge = footing.floor < 660 && landing.floor > footing.floor + 420;
                const bool escape_beam = std::any_of(beams.begin(), beams.end(), [&](const auto& beam) {
                    if (beam.tick < 2) return false;
                    const double before = std::abs(dot(here - beam.origin, turn(beam.axis)));
                    const double after = std::abs(dot(here + move * 1100 - beam.origin, turn(beam.axis)));
                    return before < 580 && after > 1000;
                });
                if ((escape_melee || escape_edge || escape_beam) && landing.floor > 890
                    && lane(m, here, here + move * 1200, wave)) act = {90, move * 1000, 3};
            }
            if (act.act == 0 && self.cast_cd == 0 && self.rech_cd == 0 && enemy
                && self.group_mask != 0 && self.attn > 41) {
                const auto& loadout = m.loadouts[m.seat];
                int rails = 0, pod_groups = 0;
                for (int i = 0; i < loadout.cap; ++i) {
                    if (loadout.slots[i] == "RAIL_BEAM") rails |= 1 << i;
                    if (loadout.slots[i] == "DRONE_POD") pod_groups |= 1 << i;
                }
                const bool can_select = loadout.os[0] == "FIRE_CONTROL" || loadout.os[1] == "FIRE_CONTROL";
                const bool out_of_rails = self.attn > 61 && rails && !(self.group_mask & rails) && length(pos(*enemy) - here) > 8900;
                const bool idle_group = (self.group_mask != initial_group_mask && m.t - last_attack > 17)
                    && length(pos(*enemy) - here) < 12500 && sight(m, here, pos(*enemy));
                const bool pod_wait = self.group_mask != initial_group_mask && (self.group_mask & ~pod_groups) == 0
                    && std::any_of(m.entities.begin(), m.entities.end(), [&](const auto& p) {
                        return p.owner == m.seat && p.kind == "DRONE_POD" && p.age < 62;
                    });
                if (can_select && (out_of_rails || idle_group || pod_wait)) act.act = 5;
            }
        }
        if (act.act == 1 || act.act >= 10) last_attack = m.t;
        return {int(move.x * 1000), int(move.y * 1000), act.act, int(act.aim.x * 10), int(act.aim.y * 10)};
    }
};
}

int main() {
    Driver driver;
    return bot::run([&](const Match& match) { return driver.decide(match); });
}

