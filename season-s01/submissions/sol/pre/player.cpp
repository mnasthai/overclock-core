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
            const double drift = u.mode == "QB" ? 3.0 : 1.4;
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
                if (last_target == u.seat) score += 600;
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
        const bool push = combat && (enemy->stagger_t > 10 || enemy->ap < 40);
        double ideal = push ? 2500 : (ffa ? 4750 : 6100);
        if (enemy && self.attn < 47) ideal += 950;
        if (enemy && self.ap > enemy->ap + 38 && !ffa) ideal += 850;
        if (enemy && m.t >= m.shrink_start && !ffa) ideal -= 950;
        std::vector<Node> destinations;
        destinations.reserve(n);
        for (int i = 0; i < n; ++i) {
            if (costs[i] == far) continue;
            const Vec p = center(m, i);
            const int remaining = expiry(m, i % m.cols, i / m.cols) - m.t - int(costs[i] / 285);
            const double low_floor = std::max(0.0, (1450 - grid[i].floor) / 950);
            double score = .33 * costs[i] + 1950 * low_floor * low_floor;
            if (remaining < 75) score += (75 - remaining) * 82;
            if (remaining < 165) score += (165 - remaining) * 12;
            const double distance = length(p - seek);
            if (combat) {
                score += std::abs(distance - ideal) * (distance < ideal ? .83 : .82);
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
            if (tile(m, p) == '*') score -= 700 + (100 - self.attn) * 8;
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

    void collectBolts(const Match& m, Vec here) {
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
            if (length(here - estimate) > 7400 || !sight(m, base, estimate)) continue;
            if (!stationary && dot(here - estimate, v) < -length(v) * 1200) continue;
            const double radius = std::max(450, p.r + 400);
            double weight = 440;
            if (p.kind == "MISSILE") weight = 890;
            if (p.kind == "REPLY_PULSE") weight = 650;
            if (rocket) weight = (p.flags & 4) ? 2600 : 1750;
            if (stationary) weight = 720;
            bolts.push_back({estimate, v, radius + (rocket ? 450 : 0), weight, !stationary});
        }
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
        collectBolts(m, here);
        const Clearance now = clearance(m, here, wave, 2100);
        Vec enemy_position, enemy_aim;
        double swing = 0, beam = 0;
        int beam_tick = 0;
        if (enemy && enemy->stagger_t < 4) {
            enemy_position = forecast(m, *enemy, 2);
            enemy_aim = unit({double(enemy->aimx), double(enemy->aimy)});
            if (enemy->mode == "MELEE" && enemy->ph < 8) swing = 4000;
            else if (enemy->melee_cd < 3 && enemy->attn >= 25) swing = 740;
            if (length(enemy_position - here) > 4400) swing = 0;
            if (enemy->mode == "CAST_LOCK" && enemy->ph <= 4
                && length(enemy_position - here) < 14300 && sight(m, enemy_position, here)) {
                const auto& slots = m.loadouts[enemy->seat].slots;
                if (std::find(slots.begin(), slots.end(), "RAIL_BEAM") != slots.end()) {
                    beam = 3000;
                    beam_tick = std::clamp(5 - enemy->ph - (m.t - enemy->seen_t), 1, 5);
                }
            }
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
                if (beam > 0 && k == beam_tick) {
                    const Vec offset = p - enemy_position;
                    const double lateral = std::abs(dot(offset, turn(enemy_aim)));
                    if (dot(offset, enemy_aim) > 0) score -= beam * std::max(0.0, 1 - lateral / 900);
                }
                for (size_t j = 0; j < bolts.size(); ++j) {
                    const auto& b = bolts[j];
                    const double distance_to_bolt = length(p - (b.p + b.v * k));
                    const double miss = std::clamp((b.radius + 360 - distance_to_bolt) / 570, 0.0, 1.0);
                    danger[j] = std::max(danger[j], miss * b.weight);
                }
            }
            for (size_t j = 0; j < bolts.size(); ++j) score -= danger[j] * threat_scale;
            score -= melee_risk;
            score += dot(p - here, wanted) * 1.05;
            if (now.floor < 1050) score += 2.8 * (clearance(m, p, wave, 1700).floor - now.floor);
            if (tile(m, here) == '*' && tile(m, p) == '*') score += 370 + (100 - self.attn) * 9.0;
            if (distance > 500) score += .20 * (distance - length(goal - p));
            if (tile(m, p) == '*' && self.attn < 90) score += 170;
            if (score > best_score) {
                best = dir;
                best_score = score;
            }
        }
        return best;
    }

    Shot offense(const Match& m, const Unit& self) const {
        const auto& loadout = m.loadouts[m.seat];
        const Vec here = pos(self);
        Shot best;
        for (const auto& u : m.units) {
            if (u.seat == self.seat || u.alive != 1 || u.vis != 1) continue;
            const Vec observed = pos(u) - here;
            const double distance = length(observed);
            const bool stagger = u.stagger_t > m.t - u.seen_t + 6;
            const double kill = u.ap <= 20 ? 22 : (u.ap <= 45 ? 5 : 0);
            if (self.melee_cd == 0 && self.attn >= 27 && distance < 3300) {
                const Vec aim = forecast(m, u, 7) - here;
                const double range = length(aim);
                const double sweep = 1220;
                const Clearance c = clearance(m, here + unit(aim) * (sweep + 300), waveAt(m, m.t + 29), 1500);
                if (range < (stagger ? 2700 : 2330) && c.floor >= 825 && c.wall >= 415
                    && sight(m, here, here + aim)) {
                    const double value = 58 + kill + (stagger ? 34 : 0) - range / 190.0;
                    if (value > best.value) best = {value, aim, 2};
                }
            }
            if (self.cast_cd || self.rech_cd) continue;
            for (int i = 0; i < loadout.cap; ++i) {
                if (!(self.group_mask & (1 << i))) continue;
                const int extra = i == self.pc ? 0 : 4;
                const std::string& kind = loadout.slots[i];
                const std::string next = i + 1 < loadout.cap ? loadout.slots[i + 1] : "";
                const bool impact = next == "HIGH_IMPACT", fast = next == "HIGH_VEL";
                const bool kv = loadout.os[1] == "KV_COMPRESS" || loadout.os[0] == "KV_COMPRESS";
                const int prop = impact ? 10 : (fast ? 6 : 0);
                int fee = 0, cast = 0;
                double value = 0, hit_time = 0;
                if (kind == "RAIL_BEAM") {
                    fee = 26; cast = 4; hit_time = 4.8;
                    if (distance < 13100) {
                        value = 67 - distance / 800.0 + (impact ? 10 : 0);
                        if (!stagger && u.mode == "FREE" && length(vel(u) - tracks[u.seat].previous) > 270) value -= 12;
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
                    hit_time = std::min(7.0, distance / 1200.0);
                    if (distance < 12200) value = 37 - distance / 1050.0;
                } else if (kind == "PULSE_RIFLE") {
                    fee = 6;
                    hit_time = std::max(0.0, distance - 390) / (fast ? 1522 : (impact ? 788 : 1050));
                    if (distance < (fast ? 8950 : 6750)) value = 43 - distance / 660.0 + (impact ? 9 : 0);
                } else if (kind == "SHOTGUN_PELLET") {
                    fee = 14;
                    hit_time = std::max(0.0, distance - 700) / (fast ? 1450 : 1000);
                    if (distance < 4300) value = 47 - distance / 185.0;
                } else continue;
                fee += prop;
                if (kv) fee -= fee * 15 / 100;
                fee += extra;
                const int reserve = cast ? (m.units.size() == 4 ? 36 : 29) : 20;
                if (value <= 0 || self.attn < fee + reserve) continue;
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
                if (!sight(m, here, here + aim)) continue;
                if (u.guard_t > hit_time && kind != "RAIL_BEAM") value -= 34;
                if (cast && distance < 2450 && !stagger && u.melee_cd < 4 && u.attn >= 25) value -= 28;
                if (cast && self.attn < fee + 37) value -= 10;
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
            const double t = -dot(rel, relative_v) / std::max(1.0, dot(relative_v, relative_v));
            if (t < .75 || t > 4.6 || length(rel + relative_v * t) > b.radius + 135) continue;
            const Vec face = (unit(b.v) * -.72 + unit(rel) * .28) * 1000;
            const double value = 57 + b.weight / 18 + (self.attn < 65 ? 18 : 0) - 2 * t;
            if (value > best.value) best = {value, length(face) > 80 ? face : rel, 4};
        }
        return best;
    }

public:
    Action decide(const Match& m) {
        const Unit& self = m.units[m.seat];
        if (self.alive != 1) return {};
        remember(m);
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
            if (act.act != 4 && self.qb_cd == 0 && self.attn >= 28 && length(move) > .9) {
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
                const bool escape_edge = footing.floor < 620 && landing.floor > footing.floor + 440;
                if ((escape_melee || escape_edge) && landing.floor > 920
                    && lane(m, here, here + move * 1200, wave)) act = {90, move * 1000, 3};
            }
            if (act.act == 0 && self.cast_cd == 0 && self.rech_cd == 0 && enemy
                && self.group_mask != 0 && self.attn > 70) {
                const auto& loadout = m.loadouts[m.seat];
                int rails = 0;
                for (int i = 0; i < loadout.cap; ++i) {
                    if (loadout.slots[i] == "RAIL_BEAM") rails |= 1 << i;
                }
                if (rails && !(self.group_mask & rails) && length(pos(*enemy) - here) > 7000) act.act = 5;
            }
        }
        return {int(move.x * 1000), int(move.y * 1000), act.act, int(act.aim.x * 10), int(act.aim.y * 10)};
    }
};
}

int main() {
    Driver driver;
    return bot::run([&](const Match& match) { return driver.decide(match); });
}

