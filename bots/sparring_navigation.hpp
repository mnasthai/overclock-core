#pragma once
#include "m1_bot.hpp"
#include "../core/m2_engine.hpp"

namespace sparring {
using Dir = m1::Vec;
constexpr auto rules=m2::match_config();

inline int distance_mm(int dx, int dy) {
    return int(m1::isqrt(m1::I64(dx)*dx + m1::I64(dy)*dy));
}

inline m2::Loadout read_kit(const bot::Loadout& wire) {
    std::ostringstream row;
    row << "LOADOUT 0 " << wire.frame_id << ' ' << wire.booster_id << ' ' << wire.chip_id
        << ' ' << wire.melee_id << ' ' << wire.os[0] << ' ' << wire.os[1] << ' ' << wire.cap;
    for (const auto& slot : wire.slots) row << ' ' << slot;
    return m2::parse_loadout(row.str(), 0);
}

// The observation describes S(t). The wave due on input t takes effect before
// the referee checks the new position. A negative horizon means the observed map.
inline int wave_at(const bot::Match& m, int ahead) {
    if (ahead < 0 || m.t + ahead < m.shrink_start) return m.wave;
    return std::max(m.wave, std::min(5, (m.t + ahead - m.shrink_start) / m.shrink_every));
}

inline char tile(const bot::Match& m, int col, int row, int wave) {
    const char loss = m.waves[row][col];
    return loss != '.' && loss - '0' <= wave ? '~' : m.terrain[row][col];
}

inline bool floor_at(const bot::Match& m, int x, int y, int lookahead) {
    if (x < 0 || y < 0 || x >= m.cols*m.cell || y >= m.rows*m.cell) return false;
    const char ground = tile(m, x/m.cell, y/m.cell, wave_at(m, lookahead));
    return ground != '~' && ground != '#';
}

// Walls stop the whole body. Only its centre must land on the deck. Extra
// pit clearance leaves room for separation and knockback when space permits.
inline bool room(const bot::Match& m, Dir p, int wave, int pit_margin, bool airborne = false) {
    const int w = m.cols*m.cell, h = m.rows*m.cell;
    if (p.x < pit_margin || p.y < pit_margin || p.x >= w-pit_margin || p.y >= h-pit_margin) return false;
    if (!airborne && tile(m, p.x/m.cell, p.y/m.cell, wave) == '~') return false;
    const int r = std::max(rules.body_r, pit_margin);
    for (int y = std::max(0, (p.y-r)/m.cell); y <= std::min(m.rows-1, (p.y+r)/m.cell); ++y) {
        for (int x = std::max(0, (p.x-r)/m.cell); x <= std::min(m.cols-1, (p.x+r)/m.cell); ++x) {
            const char ground = tile(m, x, y, wave);
            const int clearance = ground == '#' ? rules.body_r : ground == '~' && !airborne ? pit_margin : 0;
            if (clearance && m1::geometry::box_distance_sq(p, x*m.cell, y*m.cell,
                    (x+1)*m.cell, (y+1)*m.cell) < m1::I64(clearance)*clearance) return false;
        }
    }
    return true;
}

inline bool safe_footing(const bot::Match& m, int x, int y, int lookahead, int margin) {
    return room(m, {x,y}, wave_at(m,lookahead), margin);
}

inline bool segment(const bot::Match& m, Dir from, Dir to, int wave, int margin, bool airborne = false) {
    const Dir delta = to-from;
    const int stride = std::max(1, std::min(m.cell/3, 120));
    const int n = std::max(1, (std::max(std::abs(delta.x), std::abs(delta.y)) + stride-1)/stride);
    for (int i=1; i<=n; ++i) {
        if (!room(m, from + m1::scale(delta,i,n), wave, margin, airborne)) return false;
    }
    return true;
}

inline bool clear_segment(const bot::Match& m, int x0, int y0, int x1, int y1,
                          int lookahead = 0, int margin = 0) {
    return segment(m, {x0,y0}, {x1,y1}, wave_at(m,lookahead), margin);
}

class Navigator {
    // Four-way connectivity avoids cutting diagonally across wall or pit
    // corners. Waypoints are smoothed against the actual body radius.
    std::vector<unsigned char> walkable;
    std::vector<int> parent, reachable;
    int graph_wave = -2, origin = -1;
    std::vector<unsigned char> refuges;
    int refuge_wave = -2;
    static constexpr int evacuation_lead = 56;
    bool equipped = false;
    m2::UnitStats stats{m2::Loadout{}, rules};
    std::array<int,6> windup{};

    static Dir position(const bot::Match& m) {
        return {m.units[m.seat].x, m.units[m.seat].y};
    }

    static Dir center(const bot::Match& m, int id) {
        return {(id % m.cols)*m.cell + m.cell/2, (id / m.cols)*m.cell + m.cell/2};
    }

    template<class Visit>
    static void neighbors(const bot::Match& m, int at, Visit visit) {
        int x=at%m.cols, y=at/m.cols;
        if (x>0) visit(at-1);
        if (x+1<m.cols) visit(at+1);
        if (y>0) visit(at-m.cols);
        if (y+1<m.rows) visit(at+m.cols);
    }

    void prepare_refuges(const bot::Match& m) {
        const int wave=wave_at(m,evacuation_lead);
        if (wave==refuge_wave) return;
        refuge_wave=wave;
        if (wave<0) return;
        // A tile can survive the next wave while the only exit beside it is
        // lost. Mark the components that will still lead to permanent floor.
        std::vector<int> queue;
        refuges.assign(m.rows*m.cols,0);
        for (int i=0; i<int(refuges.size()); ++i) {
            Dir p=center(m,i);
            if (!room(m,p,wave,0)) continue;
            refuges[i]=1;
            if (m.waves[i/m.cols][i%m.cols]=='.') { refuges[i]=2; queue.push_back(i); }
        }
        for (size_t i=0; i<queue.size(); ++i) {
            neighbors(m,queue[i],[&](int next) {
                if (refuges[next]==1) { refuges[next]=2; queue.push_back(next); }
            });
        }
    }

    bool has_exit(const bot::Match& m, Dir p) const {
        if (refuge_wave<0) return true;
        if (!room(m,p,refuge_wave,0)) return false;
        int col=p.x/m.cell, row=p.y/m.cell;
        if (refuges[row*m.cols+col]==2) return true;
        for (int y=std::max(0,row-1); y<=std::min(m.rows-1,row+1); ++y)
            for (int x=std::max(0,col-1); x<=std::min(m.cols-1,col+1); ++x) {
                int id=y*m.cols+x;
                if (refuges[id]==2 && segment(m,p,center(m,id),refuge_wave,0)) return true;
            }
        return false;
    }

    void prepare_routes(const bot::Match& m) {
        const int wave = wave_at(m,0);
        if (wave != graph_wave) {
            graph_wave = wave;
            walkable.resize(m.rows*m.cols);
            parent.resize(walkable.size());
            reachable.reserve(walkable.size());
            for (int i=0; i<int(walkable.size()); ++i)
                walkable[i] = room(m, center(m,i), wave, 0);
            origin = -1;
            reachable.clear();
        }
        const Dir here = position(m);
        int col = std::clamp(here.x/m.cell, 0, m.cols-1);
        int row = std::clamp(here.y/m.cell, 0, m.rows-1);
        int start = row*m.cols+col;
        if (!walkable[start]) {
            // On a narrow ledge the body fits beside a wall even when the cell
            // centre does not. The first clear line past the corner can reach
            // a centre three cells away on the same ledge.
            start = -1;
            m1::I64 best = INT64_MAX;
            for (int y=std::max(0,row-3); y<=std::min(m.rows-1,row+3); ++y) {
                for (int x=std::max(0,col-3); x<=std::min(m.cols-1,col+3); ++x) {
                    int id = y*m.cols+x;
                    Dir p = center(m,id), offset = p-here;
                    auto d = m1::dot(offset,offset);
                    if (walkable[id] && d<best && segment(m,here,p,m.wave,0)) { start=id; best=d; }
                }
            }
        }
        if (start == origin && !reachable.empty()) return;
        origin = start;
        reachable.clear();
        if (start<0) return;
        std::fill(parent.begin(),parent.end(),-1);
        parent[start]=start;
        reachable.push_back(start);
        for (size_t i=0; i<reachable.size(); ++i) {
            const int at=reachable[i];
            neighbors(m,at,[&](int next) {
                if (walkable[next] && parent[next]<0) {
                    parent[next]=at;
                    reachable.push_back(next);
                }
            });
        }
    }

    Dir waypoint(const bot::Match& m, int goal) const {
        if (goal<0) return {};
        Dir here=position(m);
        // Consider the next few bends in reverse order, up to a clear shortcut.
        std::array<int,6> first{};
        int length=0;
        for (int at=goal; at!=origin; at=parent[at]) first[length++%first.size()]=at;
        for (int i=std::min(length,int(first.size())); i>0; --i) {
            Dir p=center(m,first[(length-i)%first.size()]);
            if (segment(m,here,p,m.wave,0)) return p-here;
        }
        return center(m,origin)-here;
    }

    Dir escape(const bot::Match& m) {
        prepare_routes(m);
        // Search by walking distance. An exposed narrow bridge can still be
        // the only path out, so require comfortable clearance at the refuge.
        for (int margin : {500,0}) {
            for (int at : reachable) {
                Dir p=center(m,at);
                if ((refuge_wave<0 || refuges[at]==2) && room(m,p,refuge_wave,margin))
                    return waypoint(m,at);
            }
        }
        return {};
    }

    Dir walk(const bot::Match& m, Dir desired, int speed, bool retreat) const {
        if (!desired.x && !desired.y) return {};
        const Dir here=position(m), forward=m1::direction(desired);
        constexpr Dir angles[] = {{1024,0},{946,392},{946,-392},{724,724},{724,-724},
            {392,946},{392,-946},{0,1024},{0,-1024},{-392,946},{-392,-946},
            {-724,724},{-724,-724},{-946,392},{-946,-392},{-1024,0}};
        Dir best{};
        int best_score=INT32_MIN;
        for (Dir angle : angles) {
            Dir heading{(forward.x*angle.x-forward.y*angle.y)/1024,
                        (forward.y*angle.x+forward.x*angle.y)/1024};
            Dir step=m1::scale(m1::direction(heading),speed,1024);
            const auto& me=m.units[m.seat];
            Dir drift=stats.slide_toward({me.vx,me.vy},step);
            Dir next=here+drift, after=next+stats.slide_toward(drift,step);
            if (!segment(m,here,next,m.wave,0) || !floor_at(m,next.x,next.y,0)) continue;
            // This step commits some momentum even if the next command is idle.
            // Keep a legal braking path before ranking tactical directions.
            Dir stop=next, remaining=drift;
            bool safe_stop=true;
            for (int t=1; remaining.x || remaining.y; ++t) {
                remaining=stats.slide_toward(remaining,{});
                Dir next_stop=stop+remaining;
                if (!segment(m,stop,next_stop,wave_at(m,t),0)) { safe_stop=false; break; }
                stop=next_stop;
            }
            if (!safe_stop) continue;
            if (!retreat && !has_exit(m,next)) continue;
            int score=angle.x;
            if (!retreat && !room(m,next,refuge_wave,350)) score-=1250;
            if (!retreat && !segment(m,next,after,wave_at(m,2),180)) score-=300;
            if (score>best_score) { best=heading; best_score=score; }
            if (score==1024) break;
        }
        return best;
    }

    bool safe_commit(const bot::Match& m, const bot::Action& a) const {
        const auto& me=m.units[m.seat];
        const bool boost=a.act==3;
        const int pre=boost?stats.qb_pre:stats.melee_pre, active=boost?stats.qb_travel:stats.melee_active;
        const int post=boost?stats.qb_post:stats.melee_post;
        Dir p=position(m);
        if ((!a.ax && !a.ay) || !floor_at(m,p.x,p.y,pre-1)) return false;
        Dir aim=m1::direction({a.ax,a.ay});
        for (int i=0; i<active; ++i) {
            int tick=pre+i, speed=boost?stats.qb_step:stats.melee_step;
            if (me.slow_t>tick) speed=speed*60/100;
            Dir next=p+m1::scale(aim,speed,1024);
            // Wall contact can slide or truncate a locked action. Reject a
            // blocked path. Each booster has its own airborne window.
            if (!segment(m,p,next,wave_at(m,tick-1),0,true)) return false;
            if (!(boost && i<stats.qb_gap_steps) && !floor_at(m,next.x,next.y,tick)) return false;
            p=next;
        }
        return safe_footing(m,p.x,p.y,pre+active+post+3,200) && has_exit(m,p);
    }

public:
    Dir approach(const bot::Match& m, int x, int y) {
        Dir here=position(m), goal{x,y};
        if (segment(m,here,goal,wave_at(m,6),220)) return goal-here;
        prepare_routes(m);
        int closest=-1;
        m1::I64 best=INT64_MAX;
        for (int id : reachable) {
            Dir delta=center(m,id)-goal;
            auto d=m1::dot(delta,delta);
            if (d<best) { best=d; closest=id; }
        }
        return waypoint(m,closest);
    }

    bot::Action protect(const bot::Match& m, bot::Action a) {
        const auto& me=m.units[m.seat];
        if (!me.alive || (me.mode!="FREE" && me.mode!="GUARD")) return {};
        if (!equipped) {
            auto kit=read_kit(m.loadouts[m.seat]);
            stats=m2::UnitStats(kit,rules);
            const int groups=m2::group_start_mask(kit);
            for (int pc=0; pc<kit.cap; ++pc)
                if (groups&(1<<pc)) windup[pc]=m2::compile_cast(kit,pc).windup;
            equipped=true;
        }
        if (me.mode=="GUARD" && a.act!=3) a.act=0;
        prepare_refuges(m);
        const bool retreat=!has_exit(m,position(m));
        const bool locks_fire=a.act==1 && !me.cast_cd && !me.rech_cd && windup[me.pc]>0;
        const bool qb_ready=(!me.qb_cd || me.qb_chain_t>0) && me.attn>=rules.active_floor+stats.qb_cost;
        if (a.act==3 && !qb_ready) a.act=0;
        if (a.act==2 && (me.melee_cd || me.attn<rules.active_floor+rules.blade_cost)) a.act=0;
        if (a.act==3 || a.act==2) {
            if (safe_commit(m,a) && (!retreat || a.act==3)) return a;
            if (a.act==3 && !a.mx && !a.my) { a.mx=a.ax; a.my=a.ay; }
            a.act=0;
        }
        Dir desired{a.mx,a.my};
        const bool edge_idle=!desired.x && !desired.y && !safe_footing(m,me.x,me.y,30,330);
        if (retreat || edge_idle) {
            desired=escape(m);
            if (locks_fire || a.act==4) a.act=0;
            if (retreat && !desired.x && !desired.y && qb_ready) {
                // If a shove strands us on an island, check actual dash landings.
                for (int i=0; i<16; ++i) {
                    Dir aim=m2::ballistics::rotate({1024,0},i*360/16);
                    bot::Action qb{0,0,3,aim.x,aim.y};
                    if (safe_commit(m,qb)) return qb;
                }
            }
        } else if (locks_fire && !safe_footing(m,me.x,me.y,windup[me.pc]+5,250)) a.act=0;
        int speed=stats.slide;
        if (me.mode=="GUARD" || (a.act==4 && !me.guard_cd)) speed/=2;
        if (me.slow_t>0) speed=speed*60/100;
        const auto heading=walk(m,desired,speed,retreat);
        a.mx=heading.x; a.my=heading.y;
        return a;
    }
};
} // namespace sparring
