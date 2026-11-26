#include "m1_bot.hpp"

#include <cmath>
#include <limits>
#include <memory>
#include <queue>

namespace {

constexpr double pi = 3.14159265358979323846;
constexpr int never = 1000000;
constexpr double wallRadius = 400.0;

struct Vec {
    double x = 0;
    double y = 0;
    Vec operator+(Vec b) const { return {x + b.x, y + b.y}; }
    Vec operator-(Vec b) const { return {x - b.x, y - b.y}; }
    Vec operator*(double s) const { return {x * s, y * s}; }
    Vec operator/(double s) const { return {x / s, y / s}; }
};

double dot(Vec a, Vec b) { return a.x*b.x + a.y*b.y; }
double norm2(Vec a) { return dot(a, a); }
double norm(Vec a) { return std::sqrt(norm2(a)); }
Vec unit(Vec a) { const double n = norm(a); return n > 0.1 ? a/n : Vec{}; }
Vec limited(Vec a, double cap) { return norm2(a) > cap*cap ? unit(a)*cap : a; }
Vec left(Vec a) { return {-a.y, a.x}; }
Vec position(const bot::Unit& u) { return {double(u.x), double(u.y)}; }
Vec velocity(const bot::Unit& u) { return {double(u.vx), double(u.vy)}; }

struct Clearance {
    double pit;
    double wall;
};

class Ground {
public:
    struct Node {
        Vec p;
        std::array<double, 7> pit{};
        int death = 0;
        int latest = -never;
        std::array<int, 8> edges{};
        std::array<int, 8> edgeDeath{};
    };

    explicit Ground(const bot::Match& match) : m(match) {
        pitch = std::max(1, m.cell / (m.cols*m.rows <= 3600 ? 2 : 1));
        columns = (m.cols*m.cell - 1)/pitch;
        rows = (m.rows*m.cell - 1)/pitch;
        nodes.resize(columns*rows);
        nextDeath.resize(m.cols*m.rows, never);
        for (int y = 0; y < m.rows; ++y) {
            for (int x = 0; x < m.cols; ++x) {
                const char terrain = m.terrain[y][x];
                const char wave = m.waves[y][x];
                if (terrain == '~') nextDeath[y*m.cols+x] = 0;
                else if (wave != '.') nextDeath[y*m.cols+x] =
                    m.shrink_start + (wave-'0')*m.shrink_every;
            }
        }
        for (int i = 0; i < int(nodes.size()); ++i) {
            auto& n = nodes[i];
            n.p = {double((i%columns+1)*pitch), double((i/columns+1)*pitch)};
            n.edges.fill(-1);
            const auto c = clearance(n.p, -1, 1900);
            n.pit[0] = c.pit;
            if (c.wall < wallRadius + 8 || c.pit < 150) continue;
            n.death = deathNear(n.p, 150);
            for (int wave = 0; wave < 6; ++wave) {
                const int at = m.shrink_start + wave*m.shrink_every;
                n.pit[wave+1] = clearance(n.p, at, 1900).pit;
            }
        }
        const std::array<int, 8> dx{1,1,0,-1,-1,-1,0,1}, dy{0,1,1,1,0,-1,-1,-1};
        for (int i = 0; i < int(nodes.size()); ++i) {
            auto& n = nodes[i];
            if (!n.death) continue;
            for (int d = 0; d < 8; ++d) {
                const int x = i%columns + dx[d], y = i/columns + dy[d];
                if (x < 0 || x >= columns || y < 0 || y >= rows) continue;
                const int j = y*columns+x;
                if (!nodes[j].death) continue;
                const Vec mid = (n.p + nodes[j].p)*0.5;
                const auto c = clearance(mid, -1, 470);
                if (c.wall < wallRadius+8 || c.pit < 145) continue;
                n.edges[d] = j;
                n.edgeDeath[d] = deathNear(mid, 145);
            }
        }
        buildEscapeTimes();
    }

    Clearance clearance(Vec p, int step, int cap) const {
        const double width = m.cols*m.cell, height = m.rows*m.cell;
        if (p.x < 0 || p.x >= width || p.y < 0 || p.y >= height) return {0, double(cap)};
        const double edge = std::min({p.x, p.y, width-p.x, height-p.y, double(cap)});
        double pit = edge*edge, wall = double(cap)*cap;
        const int loX = std::max(0, int(std::max(0.0, p.x-cap))/m.cell);
        const int hiX = std::min(m.cols-1, int(p.x+cap)/m.cell);
        const int loY = std::max(0, int(std::max(0.0, p.y-cap))/m.cell);
        const int hiY = std::min(m.rows-1, int(p.y+cap)/m.cell);
        for (int y = loY; y <= hiY; ++y) {
            const double dy = std::max({0.0, y*m.cell-p.y, p.y-(y+1)*m.cell});
            for (int x = loX; x <= hiX; ++x) {
                const int death = nextDeath[y*m.cols+x];
                const bool hole = death == 0 || death <= step;
                const bool solid = !hole && m.terrain[y][x] == '#';
                if (!hole && !solid) continue;
                const double dx = std::max({0.0, x*m.cell-p.x, p.x-(x+1)*m.cell});
                double& best = hole ? pit : wall;
                best = std::min(best, dx*dx + dy*dy);
            }
        }
        return {std::sqrt(pit), std::sqrt(wall)};
    }

    char terrain(Vec p, int step) const {
        if (p.x < 0 || p.y < 0 || p.x >= m.cols*m.cell || p.y >= m.rows*m.cell) return '~';
        const int x = int(p.x)/m.cell, y = int(p.y)/m.cell;
        return nextDeath[y*m.cols+x] <= step ? '~' : m.terrain[y][x];
    }

    bool line(Vec a, Vec b, int step) const {
        const Vec delta = b-a;
        const int samples = std::max(1, int(norm(delta)/(m.cell*0.28))+1);
        for (int k =  1; k <= samples; ++k) {
            if (terrain(a+delta*(double(k)/samples), step) == '#') return false;
        }
        return true;
    }

    bool corridor(Vec a, Vec b, int step, double pitMargin) const {
        const Vec delta = b-a;
        const int samples = std::max(1, int(norm(delta)/145)+1);
        for (int k = 1; k <= samples; ++k) {
            const auto c = clearance(a+delta*(double(k)/samples), step, std::max(460, int(pitMargin)+1));
            if (c.wall < wallRadius+5 || c.pit < pitMargin) return false;
        }
        return true;
    }

    double pitAt(const Node& n, int step) const {
        if (step < m.shrink_start) return n.pit[0];
        const int index = 1 + std::min(5, (step - m.shrink_start)/m.shrink_every);
        return n.pit[index];
    }

    int anchor(Vec p, int step) const {
        int best = -1;
        double cost = std::numeric_limits<double>::infinity();
        const int cx = int(std::lround(p.x/pitch))-1, cy = int(std::lround(p.y/pitch))-1;
        for (int y = std::max(0, cy-3); y <= std::min(rows-1, cy+3); ++y) {
            for (int x = std::max(0, cx-3); x <= std::min(columns-1, cx+3); ++x) {
                const int i = y*columns+x;
                const auto& n = nodes[i];
                if (n.death <= step + 1) continue;
                const double distance = norm(n.p-p);
                const double next = distance + (pitAt(n, step) < 400 ? 130 : 0);
                if (next < cost && corridor(p, n.p, step, 35)) {
                    best = i;
                    cost = next;
                }
            }
        }
        return best;
    }

    std::vector<Node> nodes;

private:
    const bot::Match& m;
    int pitch = 0;
    int columns = 0;
    int rows = 0;
    std::vector<int> nextDeath;

    int deathNear(Vec p, int pad) const {
        int result = never;
        for (int y = std::max(0, int(p.y-pad)/m.cell);
             y <= std::min(m.rows-1, int(p.y+pad)/m.cell); ++y) {
            for (int x = std::max(0, int(p.x-pad)/m.cell);
                 x <= std::min(m.cols-1, int(p.x+pad)/m.cell); ++x) {
                const double dx = std::max({0.0, x*m.cell-p.x, p.x-(x+1)*m.cell});
                const double dy = std::max({0.0, y*m.cell-p.y, p.y-(y+1)*m.cell});
                if (dx*dx+dy*dy <= pad*pad) result = std::min(result, nextDeath[y*m.cols+x]);
            }
        }
        return result;
    }

    // Work backward from persistent ground. A route's earliest closing edge
    // limits its latest departure even if the current tile survives longer.
    void buildEscapeTimes() {
        std::priority_queue<std::pair<int,int>> open;
        const int finalStep = m.shrink_start + 5*m.shrink_every;
        for (int i = 0; i < int(nodes.size()); ++i) {
            auto& n = nodes[i];
            if (n.death != never) continue;
            const auto c = clearance(n.p, finalStep, 640);
            if (c.pit < 600 || c.wall < wallRadius+8) continue;
            n.latest = never;
            open.emplace(n.latest, i);
        }
        while (!open.empty()) {
            const auto [time, i] = open.top();
            open.pop();
            const auto& n = nodes[i];
            if (time != n.latest) continue;
            for (int d = 0; d < 8; ++d) {
                const int j = n.edges[d];
                if (j < 0) continue;
                auto& other = nodes[j];
                const int travel = std::max(1, int(std::ceil(norm(n.p-other.p)/235.0)));
                const int latest = std::min({time-travel, n.edgeDeath[d]-travel-6, other.death-6});
                if (latest <= other.latest) continue;
                other.latest = latest;
                open.emplace(latest, j);
            }
        }
    }
};

struct Contact {
    const bot::Unit* u = nullptr;
    bot::Unit sampled{};
    int refreshed = -never;
    Vec p;
    Vec v;
    int seen = -never;
    bool visible = false;
};

using Contacts = std::array<Contact, 4>;

class Route {
public:
    explicit Route(const Ground& ground) : g(ground) {}

    Vec steer(const bot::Match& m, Vec p, const Contacts& contacts, int focus) {
        const bool changed = m.wave != lastWave;
        if (changed || m.t >= planned + 13 || focus != lastFocus) {
            plan(m, p, contacts, focus);
            lastWave = m.wave;
            lastFocus = focus;
            planned = m.t;
        }
        if (path.empty()) return {};
        while (cursor+1 < int(path.size()) && norm2(path[cursor]-p) < 360.0*360.0) ++cursor;
        for (int i = std::min(int(path.size())-1, cursor+9); i > cursor; --i) {
            if (norm2(path[i]-p) > 2700.0*2700.0) continue;
            if (g.corridor(p, path[i], m.t+9, 290)) {
                cursor = i;
                break;
            }
        }
        const Vec delta = path[cursor]-p;
        return norm2(delta) > 130.0*130.0 ? unit(delta) : Vec{};
    }

    bool evacuating() const { return escape; }

private:
    const Ground& g;
    std::vector<Vec> path;
    int cursor = 0;
    int planned = -never;
    int lastWave = -2;
    int lastFocus = -2;
    bool escape = false;

    void plan(const bot::Match& m, Vec p, const Contacts& contacts, int focus) {
        const int source = g.anchor(p, m.t);
        path.clear();
        cursor = 0;
        if (source < 0) return;

        const auto& start = g.nodes[source];
        const int slack = start.latest - m.t;
        escape = (start.latest > -never && slack < 105) || start.death-m.t < 115;
        const bool ffa = m.units.size() > 2;
        const Vec center{m.cols*m.cell*0.5, m.rows*m.cell*0.5};
        const bool hasTarget = focus >= 0 && m.t-contacts[focus].seen < 34;
        const Vec target = hasTarget ? contacts[focus].p : center;
        const double ideal = ffa ? 6650 : 5750;
        std::vector<Vec> hostileTurrets;
        for (const auto& e : m.entities) {
            if (e.kind == "DRONE_POD" && e.owner != m.seat && e.age < 72)
                hostileTurrets.push_back({double(e.x),double(e.y)});
        }
        const int n = int(g.nodes.size());
        const float inf = std::numeric_limits<float>::infinity();
        std::vector<float> distances(n, inf);
        std::vector<int> steps(n, never), prev(n, -1);
        using Entry = std::pair<float,int>;
        std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
        distances[source] = 0;
        steps[source] = 0;
        open.emplace(0, source);

        double best = -1.0e30;
        int goal = source;
        const int regionSize = std::max(1400,3*m.cell);
        const int regionCols = m.cols*m.cell/regionSize + 1;
        const int regionRows = m.rows*m.cell/regionSize + 1;
        std::vector<std::pair<double,int>> finalists(regionCols*regionRows, {-1.0e30,-1});
        const bool protect = !ffa && hasTarget && contacts[focus].visible &&
            ((m.t>710 && m.units[m.seat].ap>contacts[focus].u->ap+20) ||
             m.units[m.seat].attn < 35);
        const bool fragile = m.units[m.seat].attn < 47 || m.units[m.seat].ap < 85;

        while (!open.empty()) {
            const auto [dist, i] = open.top();
            open.pop();
            if (dist != distances[i]) continue;
            const auto& node = g.nodes[i];
            const int arrival = m.t + steps[i];
            double score = -dist * (escape ? 0.32 : 0.42);
            const int timeLeft = node.latest - arrival;
            const double remaining = node.death - arrival;
            const double distanceToTarget = norm(node.p-target);
            const double crowdDistance = ffa ? 4400 : 2800;
            double crowd = 0;
            for (int j = 0; j < int(contacts.size()); ++j) {
                if (m.t-contacts[j].seen > 25) continue;
                const double separation = norm(node.p-contacts[j].p);
                crowd += std::max(0.0, (j == focus ? 3000.0 : crowdDistance)-separation);
            }
            if (hasTarget) {
                score -= std::abs(distanceToTarget-ideal) * (distanceToTarget < ideal ? 0.9 : 0.64);
            } else {
                const double searchRange = focus >= 0 ? 3000.0 : 1700.0;
                score -= std::max(0.0, distanceToTarget-searchRange)*0.62;
            }
            score -= crowd * (ffa ? 0.75 : 0.38);
            for (Vec turret : hostileTurrets)
                score -= std::max(0.0, 6000.0-norm(node.p-turret))*0.38;
            if (g.terrain(node.p,arrival) == '"' && distanceToTarget > 4500) score += 480;
            const double pitMargin = g.pitAt(node, arrival+18);
            score += std::min(pitMargin, 1700.0)*0.52;
            if (m.wave >= 1) score -= std::max(0.0, 1000-pitMargin)*0.63;
            score -= std::max(0.0, 90.0-remaining)*31;
            if (node.latest > -never) {
                score -= std::max(0, 100-timeLeft)*(escape ? 66 : 29);
                if (escape) score += std::clamp(timeLeft, -160, 220)*20;
            } else if (escape || slack >= 0) {
                score -= 11500;
            }
            if (g.terrain(node.p, arrival) == '*') score += 490;
            if (g.terrain(node.p,arrival) == '*' && m.units[m.seat].attn < 65) score += 520;
            const int region = int(node.p.y)/regionSize*regionCols + int(node.p.x)/regionSize;
            if (score > finalists[region].first) finalists[region] = {score,i};

            for (int d = 0; d < 8; ++d) {
                const int j = node.edges[d];
                if (j < 0) continue;
                const auto& next = g.nodes[j];
                const double length = norm(node.p-next.p);
                const int travel = std::max(1, int(std::ceil(length/260)));
                const int then = arrival+travel;
                if (std::min(next.death, node.edgeDeath[d]) <= then+5) continue;
                const double narrow = std::max(0.0, 950-g.pitAt(next, then))/950;
                const float proposed = dist + float(length*(1.0 + 0.78*narrow*narrow));
                if (proposed >= distances[j]) continue;
                distances[j] = proposed;
                steps[j] = steps[i]+travel;
                prev[j] = i;
                open.emplace(proposed, j);
            }
        }
        for (const auto& entry : finalists) {
            if (entry.second < 0) continue;
            double score = entry.first;
            const Vec spot = g.nodes[entry.second].p;
            if (hasTarget && g.line(spot, target, m.t)) score += protect ? -1680 : 700;
            if (ffa) {
                int threats = 0;
                for (int j=0; j<int(m.units.size()); ++j) {
                    if (j==m.seat || j==focus || !contacts[j].visible) continue;
                    if (norm2(spot-contacts[j].p)<11200.0*11200.0 &&
                        g.line(spot,contacts[j].p,m.t)) ++threats;
                }
                score -= threats*(fragile ? 1220 : 610);
            }
            if (protect && g.terrain(spot,m.t) == '"') score += 740;
            if (score > best) {
                best = score;
                goal = entry.second;
            }
        }
        for (int i = goal; i != -1; i = prev[i]) path.push_back(g.nodes[i].p);
        std::reverse(path.begin(), path.end());
    }
};


struct Incoming {
    std::array<Vec, 10> at{};
    double radius = 0;
    double weight = 0;
    double splash = 0;
    int first = 1;
    int last = 0;
    bool blockable = false;
    bool beam = false;
    Vec origin;
    Vec direction;
    double length = 0;
};

struct Motion {
    std::array<Vec, 10> at{};
    double terrainScore = 0;
    double minPit = 3000;
};

struct NearbyEnemy {
    Vec p;
    Vec predicted;
    Vec facing;
    double weight;
    int strike;
};

struct FireGroup {
    std::string type;
    int slot = 0;
    int baseCost = 0;
    int windup = 0;
    double speed = 0;
    double range = 0;
    double blast = 0;
};

struct Shot {
    double value = 0;
    int act = 0;
    Vec aim;
    bool drone = false;
};

class Pilot {
public:
    explicit Pilot(const bot::Match& match)
        : g(match), route(g), heavy(match.loadouts[match.seat].frame_id == "HEAVY_FRAME"),
          quantum(heavy ? 330.0 : 440.0), acceleration(heavy ? 110.0 : 440.0) {
        const auto& kit = match.loadouts[match.seat];
        kv = kit.os[0] == "KV_COMPRESS" || kit.os[1] == "KV_COMPRESS";
        fireControl = kit.os[0] == "FIRE_CONTROL" || kit.os[1] == "FIRE_CONTROL";
        for (int i = 0; i < int(kit.slots.size()); ++i) {
            const auto& name = kit.slots[i];
            FireGroup f;
            if (name == "PULSE_RIFLE") f = {name, i, 6, 0, 1050, 8800, 0};
            else if (name == "MISSILE") f = {name, i, 12, 0, 530, 12400, 0};
            else if (name == "BAZOOKA") f = {name, i, 18, 3, 520, 13700, 1600};
            else if (name == "RAIL_BEAM") f = {name, i, 26, 4, 0, 13800, 0};
            else if (name == "PRISM_WALL") f = {name, i, 14, 0, 0, 14000, 0};
            else if (name == "DRONE_POD") f = {name, i, 24, 0, 0, 8300, 0};
            else if (name == "SHOTGUN_PELLET") f = {name, i, 14, 0, 950, 5100, 0};
            else continue;
            if (i+1 < int(kit.slots.size()) && kit.slots[i+1] == "HIGH_IMPACT") {
                f.baseCost += 10;
                f.speed *= 0.75;
                f.blast *= 1.5;
            }
            if (i+1 < int(kit.slots.size()) && kit.slots[i+1] == "HIGH_VEL") {
                f.baseCost += 6;
                f.speed *= 1.45;
                f.range *= 1.35;
            }
            if (kv) f.baseCost -= 15*f.baseCost/100;
            groups.push_back(f);
            allGroups |= 1 << i;
        }
        for (int i = 0; i < 16; ++i) {
            const double angle = 2*pi*i/16;
            bearings[i] = {std::cos(angle), std::sin(angle)};
        }
    }

    bot::Action decide(const bot::Match& m) {
        const auto& self = m.units[m.seat];
        if (self.alive != 1) return {};
        const Vec p = position(self);
        const Vec v = velocity(self);
        updateContacts(m);
        const int focus = pickFocus(m, p);
        const Vec aim = focus >= 0 ? contacts[focus].p-p : Vec{};
        if (self.mode != "FREE" && self.mode != "GUARD") return action({}, 0, aim);

        const Vec guide = route.steer(m, p, contacts, focus);
        const auto ground = g.clearance(p, m.t, 2400);
        const auto incoming = threats(m, p);
        const bool ffa = m.units.size() > 2;
        const double glide = quantum * (self.slow_t ? 0.64 : 1.0) * (self.mode == "GUARD" ? 0.5 : 1.0);
        Motion best;
        Vec move;
        double bestScore = -1.0e30;
        const Vec flank = unit(left(aim)) * (m.t%104 < 52 ? 1 : -1);
        const double guideWeight = route.evacuating() ? 1.42 : 0.74;
        bool facingRail = false;
        if (focus >= 0 && contacts[focus].visible) {
            const auto& slots = m.loadouts[focus].slots;
            facingRail = std::find(slots.begin(),slots.end(),"RAIL_BEAM") != slots.end() &&
                g.line(p,contacts[focus].p,m.t) && norm2(aim)<14200.0*14200.0;
        }
        const auto dangerNear = nearbyEnemies(m, p);
        bool hiddenRail = false;
        Vec suspected;
        int recent = -never;
        for (const auto& foe : m.units) {
            if (foe.seat == m.seat || foe.alive == 0 || (foe.vis && foe.alive == 1)) continue;
            const auto& kit = m.loadouts[foe.seat].slots;
            if (std::find(kit.begin(),kit.end(),"RAIL_BEAM") == kit.end()) continue;
            hiddenRail = true;
            const auto& memory = contacts[foe.seat];
            if (memory.seen > recent) { recent=memory.seen; suspected=memory.p; }
        }
        const double angle = (m.t/33 + 2*m.seat)*1.47;
        Vec patrol{std::cos(angle),std::sin(angle)};
        if (m.t-recent < 160 && norm2(suspected-p)>500.0*500.0)
            patrol = unit(left(suspected-p))*(dot(patrol,left(suspected-p))>=0 ? 1.0 : -1.0);
        const bool blind = hiddenRail && (focus < 0 || !contacts[focus].visible);
        auto consider = [&](Vec direction) {
            Motion candidate = trace(m, p, v, direction, glide);
            const Vec d = candidate.at[7]-p;
            double score = candidate.terrainScore + dot(d, guide)*guideWeight;
            if (focus >= 0) {
                const double current = norm(aim), after = norm(contacts[focus].p-candidate.at[7]);
                score += std::clamp(after-current, -1800.0, 1800.0) *
                    (current < (ffa ? 5300 : 3950) ? 0.50 : current > 7900 ? -0.24 : 0.0);
                score += dot(d, flank)*(norm2(guide) < 0.01 ? 0.23 : 0.09);
                if (facingRail && !route.evacuating()) {
                    const double lateral = std::abs(dot(d,flank));
                    score += std::min(1750.0,lateral)*0.56;
                }
                for (size_t j = 0; j < m.units.size(); ++j) {
                    if (int(j) == focus || m.t-contacts[j].seen > 16) continue;
                    const double old = norm(contacts[j].p-p);
                    const double next = norm(contacts[j].p-candidate.at[7]);
                    if (old < 5350) score += (next-old)*0.34;
                }
            }
            if (blind && !route.evacuating()) {
                score += std::abs(dot(d,patrol))*0.45 + dot(d,patrol)*0.29;
                if (g.terrain(candidate.at[7],m.t+7) == '"') score += 320;
            }
            score -= danger(candidate, incoming, 7);
            score -= meleeDanger(m, candidate, dangerNear);
            if (score > bestScore) {
                bestScore = score;
                best = candidate;
                move = direction;
            }
        };
        consider({});
        if (norm2(guide) > 0.1) consider(guide);
        for (Vec d : bearings) consider(d);

        const double movingDanger = danger(best, incoming, 6);
        const double approachingDanger = meleeDanger(m, best, dangerNear);
        const Incoming* guard = nullptr;
        Vec guardAim;
        double guardValue = 0;
        for (const auto& threat : incoming) {
            if (!threat.blockable) continue;
            for (int k = 1; k <= std::min(threat.last, 5); ++k) {
                const double separation = norm(threat.at[k]-best.at[k]);
                const double close = std::clamp((threat.radius+200-separation)/330.0, 0.0, 1.0);
                const double value = threat.weight*close + (ground.pit < 1400 && close > 0.5 ? 260 : 0);
                if (value <= guardValue || !g.line(threat.at[k-1], best.at[k], m.t+k)) continue;
                const Vec incomingFrom = threat.at[0]-p;
                if (norm2(incomingFrom) < 70*70) continue;
                guard = &threat;
                guardValue = value;
                guardAim = incomingFrom;
            }
        }

        if ((movingDanger + approachingDanger > 830 ||
             (route.evacuating() && ground.pit < 380 && norm(v) > 350)) &&
            (self.qb_cd == 0 || self.qb_chain_t > 0) && self.attn >= 20) {
            const Vec dash = chooseDash(m, p, v, guide, best, incoming, dangerNear,
                                        movingDanger + approachingDanger);
            if (norm2(dash) > 0.1 && (!guard || guardValue < 1120 || ground.pit < 950)) {
                return action(move, 3, dash);
            }
        }
        if (self.mode != "FREE") return action(move, 0, aim);
        if (guard && guardValue >= (self.attn >= 36 ? 530 : 770) + (facingRail ? 180 : 0) && self.guard_cd == 0) {
            return action(move, 4, guardAim);
        }

        Shot shot;
        if (self.cast_cd == 0 && self.rech_cd == 0) {
            shot = chooseFire(m, p, best, incoming, dangerNear, ground.pit, movingDanger);
        }

        if (self.melee_cd == 0 && self.attn >= 34 && movingDanger + approachingDanger < 960 &&
            (focus >= 0 || shot.value < 1200)) {
            Shot sword = chooseMelee(m, p, v, ground.pit);
            if (sword.value > shot.value) shot = sword;
        }

        if (shot.act) {
            if (shot.drone) lastDrone = m.t;
            if (shot.act == 1 || shot.act >= 10) {
                const int slot = shot.act == 1 ? self.pc : shot.act-10;
                if (m.loadouts[m.seat].slots[slot] == "PRISM_WALL") lastWall = m.t;
            }
            if (shot.act == 1 || shot.act >= 10) lastFired = m.t;
            return action(move, shot.act, shot.aim);
        }
        bool usefulRemaining = false;
        for (const auto& f : groups) {
            if (!(self.group_mask & (1 << f.slot))) continue;
            if (f.type == "DRONE_POD" && m.t-lastDrone < 58) continue;
            if (f.type == "PRISM_WALL" && incoming.empty()) continue;
            usefulRemaining = true;
        }
        if (fireControl && self.rech_cd == 0 && self.cast_cd == 0 && self.group_mask &&
            self.group_mask != allGroups && (!usefulRemaining ||
            (m.t-lastFired > 14 && (focus >= 0 || m.t-lastFired > 27)))) {
            return action(move, 5, aim);
        }
        return action(move, 0, aim);
    }

private:
    Ground g;
    Route route;
    Contacts contacts{};
    std::vector<FireGroup> groups;
    std::array<Vec, 16> bearings{};
    const bool heavy;
    const double quantum;
    const double acceleration;
    bool kv = false;
    bool fireControl = false;
    int allGroups = 0;
    int previousFocus = -1;
    int lastFired = -never;
    int lastDrone = -never;
    int lastWall = -never;

    static bot::Action action(Vec move, int act, Vec aim) {
        const Vec a = unit(aim)*10000;
        return {int(std::lround(move.x*10000)), int(std::lround(move.y*10000)), act,
                int(std::lround(a.x)), int(std::lround(a.y))};
    }

    Vec extrapolate(const bot::Match& m, Vec p, Vec v, double steps) const {
        const int n = std::max(1, int(std::ceil(steps)));
        for (int i = 0; i < n; ++i) {
            const Vec next = p+v*(steps/n);
            const char tile = g.terrain(next, m.t);
            if (tile == '~' || tile == '#') break;
            p = next;
        }
        return p;
    }

    void updateContacts(const bot::Match& m) {
        for (const auto& u : m.units) {
            if (u.seat == m.seat) continue;
            auto& c = contacts[u.seat];
            c.visible = u.vis && u.alive == 1;
            if (u.alive == 0) {
                c = {};
                continue;
            }
            if (!c.visible) continue;
            c.sampled = u;
            c.u = &c.sampled;
            c.refreshed = m.t;
            c.seen = u.seen_t;
            const double speed = m.loadouts[u.seat].frame_id == "LIGHT_FRAME" ? 440 : 380;
            c.v = limited(velocity(u), speed);
            if (u.mode == "STAGGER" || u.mode == "CAST_LOCK" || u.mode == "CANCEL_RECOVERY") {
                c.v = c.v*0.2;
            } else if (u.mode == "QB" || u.mode == "MELEE") {
                c.v = c.v*0.62;
            }
            c.p = extrapolate(m, position(u), c.v, std::clamp(m.t-c.seen, 0, 8));
        }
    }

    int pickFocus(const bot::Match& m, Vec p) {
        double best = -1.0e30;
        int result = -1;
        for (int i = 0; i < int(m.units.size()); ++i) {
            const auto& c = contacts[i];
            const int age = m.t-c.seen;
            if (i == m.seat || age > 30) continue;
            const double distance = norm(c.p-p);
            double score = -distance - age*115;
            if (c.visible) {
                if (g.line(p, c.p, m.t)) score += 1160;
                if (m.units.size() > 2) {
                    score += std::max(0, 125-c.u->ap)*17;
                    if (c.u->stagger_t > age+4) score += 700;
                }
            }
            if (i == previousFocus) score += 520;
            if (score <= best) continue;
            best = score;
            result = i;
        }
        previousFocus = result;
        return result;
    }

    // Predict acceleration and wall sliding before choosing a steering input.
    Motion trace(const bot::Match& m, Vec p, Vec v, Vec direction, double speed) const {
        Motion trajectory;
        trajectory.at[0] = p;
        const Vec desired = direction*speed;
        v = limited(v, quantum*1.45);
        const int cap = 1520;
        const auto first = g.clearance(p, m.t, cap);
        const double wallFloor = std::min(wallRadius, first.wall-1);
        for (int k = 1; k < int(trajectory.at.size()); ++k) {
            v = v + limited(desired-v, acceleration);
            Vec q = p+v;
            auto c = g.clearance(q, m.t+k, cap);
            if (c.wall < wallFloor && c.pit > 0) {
                const Vec slideX{q.x, p.y}, slideY{p.x, q.y};
                const auto cx = g.clearance(slideX, m.t+k, cap);
                const auto cy = g.clearance(slideY, m.t+k, cap);
                if (cx.wall >= wallFloor && cx.pit > 0 && (std::abs(v.x) >= std::abs(v.y) || cy.wall < wallFloor)) {
                    q = slideX;
                    c = cx;
                } else if (cy.wall >= wallFloor && cy.pit > 0) {
                    q = slideY;
                    c = cy;
                } else {
                    q = p;
                    c = g.clearance(p, m.t+k, cap);
                }
                v = q-p;
                trajectory.terrainScore -= 30;
            }
            trajectory.at[k] = q;
            trajectory.minPit = std::min(trajectory.minPit, c.pit);
            const double narrow = std::max(0.0, 720.0-c.pit)/720.0;
            trajectory.terrainScore -= 230*narrow*narrow;
            if (c.pit <= 0.01) trajectory.terrainScore -= 100000.0/(k+1);
            if (c.wall < 405) trajectory.terrainScore -= 35;
            p = q;
        }
        return trajectory;
    }

    // Enemy projectiles arrive in an older snapshot than our own position.
    std::vector<Incoming> threats(const bot::Match& m, Vec p) const {
        std::vector<Incoming> output;
        for (const auto& enemy : m.units) {
            if (enemy.seat == m.seat || enemy.alive != 1 || !enemy.vis) continue;
            const auto& slots = m.loadouts[enemy.seat].slots;
            if (std::find(slots.begin(),slots.end(),"RAIL_BEAM") == slots.end()) continue;
            const int elapsed = m.t-enemy.seen_t;
            if (enemy.mode != "CAST_LOCK" || enemy.ph+elapsed >= 5 || elapsed > 4) continue;
            const Vec origin = position(enemy);
            const Vec direction = unit({double(enemy.aimx),double(enemy.aimy)});
            const Vec delta = p-origin;
            if (dot(delta,direction) < -1500 || norm2(delta) > 15700.0*15700.0) continue;
            Incoming laser;
            laser.beam = true;
            laser.origin = origin;
            laser.direction = direction;
            laser.first = laser.last = std::clamp(5-enemy.ph-elapsed,1,5);
            laser.weight = 3250;
            laser.length = 14000;
            for (double d=400; d<laser.length; d+=160) {
                if (g.terrain(origin+direction*d,m.t) == '#') { laser.length = d; break; }
            }
            output.push_back(laser);
        }
        for (const auto& e : m.entities) {
            if (e.owner == m.seat) {
                if (e.kind == "BAZOOKA") considerOwnRound(m, p, e, output);
                continue;
            }
            if (e.kind == "PRISM_WALL" || e.kind == "RECON_BEACON" ||
                e.kind == "RETURN_BEACON" || e.kind == "DRONE_POD" || e.kind == "PHASE_ANCHOR") continue;
            const bool missile = e.kind == "MISSILE";
            const bool mine = e.kind == "PROX_MINE", gravity = e.kind == "GRAV_WELL";
            const bool bazooka = e.kind == "BAZOOKA";
            const Vec start{double(e.x), double(e.y)};
            Vec v{double(e.vx), double(e.vy)};
            if (norm2(v) < 20*20 && !mine && !gravity) continue;
            if (norm2(start-p) > 13500.0*13500.0) continue;
            Incoming risk;
            risk.radius = mine ? 1500 : gravity ? 1120 : wallRadius+e.r;
            risk.weight = mine ? 1560 : gravity ? 960 : bazooka ? 1530 :
                          missile ? 945 : e.kind == "SHOTGUN_PELLET" ? 410 : 570;
            if (e.flags & 4) risk.weight *= 1.23;
            risk.splash = bazooka ? ((e.flags & 4) ? 2400 : 1600) : 0;
            risk.blockable = !mine && !gravity;
            const int age = std::clamp(m.t-m.seen, 0, 8);
            Vec q = start;
            bool gone = false;
            for (int k = 0; k < age; ++k) {
                if (!g.line(q, q+v, m.t)) {
                    gone = true;
                    break;
                }
                q = q + v;
            }
            if (gone || norm2(q-p) > 11200.0*11200.0) continue;
            risk.at[0] = q;
            for (int k = 1; k < int(risk.at.size()); ++k) {
                if (missile && norm2(v) > 20*20 && norm2(p-q) > 400*400) {
                    const Vec bearing = unit(v)*0.94 + unit(p-q)*0.06;
                    v = unit(bearing)*std::min(850.0, norm(v)+20);
                }
                const Vec next = q+v;
                if (!g.line(q, next, m.t+k)) {
                    if (bazooka) {
                        risk.at[k] = next;
                        risk.last = k;
                    }
                    break;
                }
                q = next;
                risk.at[k] = q;
                risk.last = k;
            }
            if (risk.last) output.push_back(risk);
        }
        return output;
    }

    bool shellLane(Vec from, Vec to, double radius, int t) const {
        const Vec offset = left(unit(to-from))*radius;
        return g.line(from,to,t) && g.line(from+offset,to+offset,t) &&
            g.line(from-offset,to-offset,t);
    }

    void considerOwnRound(const bot::Match& m, Vec p, const bot::Projectile& e,
                          std::vector<Incoming>& output) const {
        Vec q{double(e.x), double(e.y)};
        const Vec v{double(e.vx), double(e.vy)};
        if (norm2(q-p) > 4800.0*4800.0 || norm2(v) < 30*30 || g.clearance(p, m.t+10, 1820).pit >= 1800) return;
        const double radius = (e.flags & 4) ? 2400 : 1600;
        for (int k = 1; k < 9; ++k) {
            const Vec next = q+v;
            bool hit = !shellLane(q, next, e.r, m.t+k);
            for (const auto& c : contacts) {
                if (!c.visible || norm2(c.p-next) > 3100.0*3100.0) continue;
                if (norm2(extrapolate(m,c.p,c.v,k)-next) < 660.0*660.0) hit = true;
            }
            if (hit) {
                if (norm2(next-p) < (radius+1900)*(radius+1900)) {
                    Incoming splash;
                    splash.radius = radius-130;
                    splash.weight = 2050;
                    splash.first = splash.last = k;
                    splash.at[k] = next;
                    output.push_back(splash);
                }
                return;
            }
            q = next;
        }
    }

    // Self-damage is live. Reserve a clear runway past the blast radius,
    // including the side of the shell and opponents closing on the muzzle.
    bool safeBlast(const bot::Match& m, const FireGroup& group, Vec p, Vec firing, double pit) const {
        const double upcoming = g.clearance(p, m.t+12, 1620).pit;
        const Vec recoil = p-unit(firing)*1410;
        const auto stop = g.clearance(recoil,m.t+27,850);
        if (std::min(pit, upcoming) >= 1900 && stop.pit > 690 &&
            norm2(firing) > 3050.0*3050.0 && shellLane(p,p+unit(firing)*2500,190,m.t+4)) return true;
        const double runway = group.blast + 290;
        const Vec dir = unit(firing);
        if (norm2(firing) < (runway+270)*(runway+270) ||
            !shellLane(p, p+dir*runway, group.blast > 1601 ? 185 : 120, m.t+group.windup)) {
            return false;
        }
        for (const auto& c : contacts) {
            if (!c.visible || norm2(c.p-p) > (runway+1850)*(runway+1850)) continue;
            if (dot(c.p-p, dir) < -430) continue;
            for (int k = 1; 400+k*group.speed <= runway+180; ++k) {
                const Vec tip = p + dir*(400+k*group.speed);
                if (norm2(extrapolate(m,c.p,c.v,k+group.windup)-tip) < 665.0*665.0) return false;
            }
        }
        return true;
    }

    static double danger(const Motion& path, const std::vector<Incoming>& attacks, int horizon) {
        double total = 0;
        for (const Incoming& attack : attacks) {
            if (attack.beam) {
                if (attack.first > horizon) continue;
                const Vec delta = path.at[attack.first]-attack.origin;
                const double along = dot(delta,attack.direction);
                const double side = std::abs(dot(delta,left(attack.direction)));
                if (along > -180 && along < attack.length+100)
                    total += attack.weight*std::clamp((890.0-side)/600.0,0.0,1.0);
                continue;
            }
            double worst = 0;
            const int last = std::min(horizon, attack.last);
            for (int k = attack.first; k <= last; ++k) {
                double distance = norm2(path.at[k]-attack.at[k]);
                if (attack.first == 1) {
                    const Vec midDelta = (path.at[k]+path.at[k-1]-attack.at[k]-attack.at[k-1])*0.5;
                    distance = std::min(distance, norm2(midDelta));
                }
                distance = std::sqrt(distance);
                const double hit = std::clamp((attack.radius+360-distance)/525.0, 0.0, 1.0);
                const double edgeSplash = attack.splash > 0 ?
                    0.29*std::max(0.0, 1-distance/attack.splash) : 0;
                worst = std::max(worst, (hit+edgeSplash)*(1.0-0.075*(k-1)));
            }
            total += worst*attack.weight;
        }
        return total;
    }

    std::vector<NearbyEnemy> nearbyEnemies(const bot::Match& m, Vec p) const {
        std::vector<NearbyEnemy> enemies;
        for (const auto& e : m.units) {
            const auto& c = contacts[e.seat];
            const int age = m.t-c.seen;
            if (e.seat == m.seat || !c.visible || age > 7) continue;
            const double range = norm(p-c.p);
            if (range > 7100 || e.stagger_t > age+3 || !g.line(c.p, p, m.t)) continue;
            const Vec aim = unit({double(e.aimx), double(e.aimy)});
            const bool winding = e.mode == "MELEE" && e.ph+age <= 8;
            const double closing = std::max(0.0,dot(c.v, unit(p-c.p)));
            const double weight = winding ? 1.18 : std::clamp(0.24 + closing/420, 0.24, 1.05);
            enemies.push_back({c.p, extrapolate(m, c.p, c.v, 6.5), aim, weight, winding ? std::max(1,7-e.ph-age) : 0});
        }
        return enemies;
    }

    double meleeDanger(const bot::Match& m, const Motion& path,
                       const std::vector<NearbyEnemy>& enemies) const {
        const auto& self = m.units[m.seat];
        const double resource = self.attn < 50 ? 1.36 : 0.91;
        double total = 0;
        for (const auto& e : enemies) {
            if (e.strike && e.strike <= 8) {
                const Vec q = path.at[e.strike];
                const Vec delta = q-e.p;
                const double forward = dot(delta, e.facing), side = std::abs(dot(delta,left(e.facing)));
                if (forward > -300 && forward < 3170 && side < 1530) {
                    total += (2010 + (1525-side)*0.47)*resource;
                }
            }
            const Vec q = path.at[7];
            const double range = norm(q-e.predicted);
            if (range >= 3900) continue;
            total += (3900-range)*e.weight*0.34*resource;
            if (range >= 3050 && !e.strike) continue;
            const Vec pushed = q+unit(q-e.predicted)*1200;
            const auto edge = g.clearance(pushed, m.t+9, 760);
            total += std::max(0.0, 710-edge.pit)*1.48*e.weight*resource;
        }
        return total;
    }

    Vec chooseDash(const bot::Match& m, Vec p, Vec v, Vec guide, const Motion& baseline,
                   const std::vector<Incoming>& incoming, const std::vector<NearbyEnemy>& enemies,
                   double baselineRisk) const {
        double best = 0;
        Vec result;
        const Vec start = p+limited(v, quantum)*0.45;
        for (Vec dir : bearings) {
            const Vec finish = start+dir*1100;
            if (!g.corridor(p, finish, m.t+8, 430)) continue;
            Motion dash;
            dash.at.fill(finish);
            dash.at[0] = p;
            dash.at[1] = start;
            dash.at[2] = start+dir*550;
            const double collision = danger(dash, incoming, 7)*0.66 + meleeDanger(m,dash,enemies);
            const double shelter = g.clearance(finish, m.t+9, 1800).pit;
            const double score = baselineRisk-collision-600 +
                dot(finish-baseline.at[4], guide)*(route.evacuating() ? 0.55 : 0.29) +
                std::clamp(shelter-baseline.minPit, -600.0, 950.0)*0.37;
            if (score > best) {
                best = score;
                result = dir;
            }
        }
        return result;
    }

    // Score each available fire-control group independently against visible
    // targets. A charged shot trades movement and attention for its impact.
    Shot chooseFire(const bot::Match& m, Vec p, const Motion& movement,
                    const std::vector<Incoming>& incoming, const std::vector<NearbyEnemy>& enemies,
                    double pit, double movingDanger) const {
        const auto& self = m.units[m.seat];
        Shot best;
        const bool ffa = m.units.size() > 2;
        const Motion stationary = trace(m, p, velocity(self), {}, quantum);
        const double stationaryDanger = danger(stationary, incoming, 7) + meleeDanger(m, stationary, enemies);
        double close = 12000;
        for (const auto& e : enemies) close = std::min(close, norm(e.p-p));
        for (const auto& f : groups) {
            if (!(self.group_mask & (1 << f.slot)) || (!fireControl && self.pc != f.slot)) continue;
            const int cost = f.baseCost + (self.pc == f.slot ? 0 : 4);
            const int reserve = (route.evacuating() || pit < 1200 ? 23 : 16) +
                int(std::clamp((5600.0-close)/255.0, 0.0, 13.0)) + (movingDanger > 620 ? 8 : 0);
            if (self.attn < cost + reserve) continue;
            const bool drone = f.type == "DRONE_POD";
            const bool missile = f.type == "MISSILE";
            const bool beam = f.type == "RAIL_BEAM";
            const bool wall = f.type == "PRISM_WALL";
            if (wall && (m.t-lastWall < 29 || route.evacuating())) continue;
            const bool blast = f.blast > 0;
            if (drone && (m.t-lastDrone < 76 || pit < 500)) continue;
            if (f.windup && (stationaryDanger > 950 || pit < 650 ||
                (route.evacuating() && g.clearance(p, m.t+f.windup+18, 680).pit < 620))) continue;

            for (int id = 0; id < int(m.units.size()); ++id) {
                const auto& c = contacts[id];
                if (id == m.seat || !c.u) continue;
                const int age = m.t-c.seen;
                if (c.visible ? age>8 : (age>(drone ? 25 : 9) || (!drone && !missile && !beam))) continue;
                const auto& enemy = c.sampled;
                const Vec estimate = c.visible ? c.p : extrapolate(m,c.p,c.v,std::min(4,m.t-c.refreshed));
                const double distance = norm(estimate-p);
                if (distance < 290 || distance > f.range) continue;
                if (enemy.qb_iframe && !beam && !drone && !missile && !blast && distance < 2050) continue;
                if (enemy.guard_t > 2 && !wall && !beam && !missile && !blast && distance < 3800 &&
                    dot(unit(p-c.p), unit({double(enemy.aimx),double(enemy.aimy)})) > 0.4) continue;
                double horizon = f.windup;
                if (missile) horizon = std::min(4.0, 1.0+distance/3000);
                else if (f.speed > 0) horizon += std::max(0.0, distance-420)/f.speed;
                const int still = enemy.stagger_t-(m.t-c.seen);
                const double lead = still > f.windup+2 ? 0 : missile ? horizon :
                    std::min(blast ? 12.0 : 10.0, horizon);
                // Enemy samples often arrive while the target is braking or reversing.
                // A beam locks its direction once, so use the measured position on this group.
                const Vec predicted = beam && c.visible ? position(enemy) : extrapolate(m, estimate, c.v, lead);
                const Vec from = p + (f.windup ? Vec{} : (movement.at[1]-p)*0.45);
                const Vec firing = predicted-from;
                if (!drone && !g.line(from, predicted, m.t+f.windup)) continue;
                if (blast && !safeBlast(m, f, p, firing, pit)) continue;
                if (drone && !g.line(from, c.p, m.t) && distance > 4200) continue;
                const double targetPit = g.clearance(predicted, m.t+f.windup, 2400).pit;

                double value = 0;
                if (missile) value = 645 + 0.027*std::min(7500.0, distance) - 13.0*std::max(0.0, (distance-9200)/1000);
                else if (beam) {
                    value = 1100 - norm(c.v)*0.81 + (enemy.guard_t > 0 ? 190 : 0);
                    if (enemy.mode == "CAST_LOCK" || enemy.mode == "MELEE") value += 125;
                    if (enemy.mode == "QB") value -= 180;
                    if (enemy.ap <= 19) value += 500;
                    if (enemy.attn < 44 && f.baseCost > 27) value += 155;
                } else if (wall) {
                    value = 0;
                    for (const auto& warning : incoming) {
                        if (warning.beam && norm2(warning.origin-c.p) < 1800.0*1800.0)
                            value = std::max(value, 1370.0);
                    }
                    if (self.attn < 48 && movingDanger > 550) value = std::max(value, 820.0);
                }
                else if (blast) value = 775 - norm(c.v)*0.63 - distance*0.023 +
                    std::max(0.0, 1750-targetPit)*0.36 + (f.blast > 1601 ? 150 : 0);
                else if (drone) value = (ffa ? 1270 : 1240) + (distance < 6700 ? 150 : -250);
                else if (f.type == "SHOTGUN_PELLET") value = 740 - distance*0.06;
                else value = 465 + (distance < 5600 ? 75 : 0) - distance*0.026;
                if (wall && value <= 0) continue;
                value += still > f.windup+3 ? 135 : 0;
                if (blast && distance > 11000 && norm(c.v) > 290) value -= 105;
                if (blast && targetPit < 1350 && distance < 9800 && !enemy.guard_t) value += 195;
                value += ffa ? std::max(0, 86-enemy.ap)*3.8 : std::max(0, 26-enemy.attn)*2.6;
                value -= (self.pc == f.slot ? 0 : 65) + (m.t-c.seen)*14;
                if (f.windup) value -= stationaryDanger*0.36 + (route.evacuating() ? 175 : 0);
                if (beam && c.visible && (enemy.mode == "CAST_LOCK" || enemy.mode == "STAGGER")) value += 95;
                if (!c.visible) value -= drone ? 130 : 235+12*age;
                if (value <= best.value || value < 155) continue;
                best = {value, fireControl && self.pc != f.slot ? 10+f.slot : 1, firing, drone};
            }
        }
        return best;
    }

    Shot chooseMelee(const bot::Match& m, Vec p, Vec v, double pit) const {
        if (pit < 650 || route.evacuating()) return {};
        Shot best;
        const Vec estimatedStart = p+limited(v, quantum)*0.35;
        for (const auto& e : m.units) {
            const auto& c = contacts[e.seat];
            const int age = m.t-c.seen;
            if (e.seat == m.seat || !c.visible || age > 4) continue;
            const bool immobilized = e.stagger_t > age+7;
            if (!immobilized && e.guard_t < 2 && e.mode != "CAST_LOCK" && e.ap > 22) continue;
            const Vec q = extrapolate(m, c.p, c.v, immobilized ? 0 : 6);
            const double distance = norm(q-estimatedStart);
            if (distance < 420 || distance > (immobilized ? 2900 : 2100)) continue;
            const Vec dir = unit(q-estimatedStart);
            if (!g.line(p, q, m.t) ||
                !g.corridor(p, estimatedStart+dir*1300, m.t+19, 560)) continue;
            const double value = 920 + (immobilized ? 210 : 0) + (e.ap <= 22 ? 170 : 0);
            if (value > best.value) best = {value, 2, dir, false};
        }
        return best;
    }
};

} // namespace

int main() {
    // The SDK retains one Match for the lifetime of this process.
    std::unique_ptr<Pilot> pilot;
    return bot::run([&](const bot::Match& match) {
        if (!pilot) pilot = std::make_unique<Pilot>(match);
        return pilot->decide(match);
    });
}

