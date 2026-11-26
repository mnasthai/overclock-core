#pragma once
// OVERCLOCK M1. The referee owns I/O. All simulation coordinates and times are integers.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace m1 {

using I64 = std::int64_t;
struct Vec { int x = 0, y = 0; };
inline Vec operator+(Vec a, Vec b) { return {a.x+b.x, a.y+b.y}; }
inline Vec operator-(Vec a, Vec b) { return {a.x-b.x, a.y-b.y}; }
inline I64 dot(Vec a, Vec b) { return I64(a.x)*b.x + I64(a.y)*b.y; }
inline Vec scale(Vec v, I64 n, I64 d) { return {int(v.x*n/d), int(v.y*n/d)}; }
inline I64 isqrt(I64 n) {
    if (n < 2) return n;
    // Start just above the root so millimetre CCD needs only a few divisions.
    // Both paths compute the bit width exactly; no platform floating point.
#if defined(__GNUC__) || defined(__clang__)
    const int bits=64-__builtin_clzll(static_cast<unsigned long long>(n));
#else
    int bits=1;
    auto value=static_cast<std::uint64_t>(n);
    for (int shift : {32,16,8,4,2,1})
        if (value>>shift) { value>>=shift; bits+=shift; }
#endif
    I64 root=I64{1}<<((bits+1)/2);
    for (;;) {
        const I64 next=(root+n/root)/2;
        if (next>=root) return root;
        root=next;
    }
}
inline Vec direction(Vec v) {
    if (!v.x && !v.y) return {};
    // Scale BEFORE sqrt: even (1,1) has the same diagonal speed as (1000,1000).
    return scale(v, 1024LL*1024, isqrt(dot(v,v)*1024*1024));
}
inline bool in_front(Vec aim, Vec delta) {
    const I64 projection = dot(aim,delta);
    return projection >= 0 && 4*projection*projection >= dot(aim,aim)*dot(delta,delta);
}

struct Config {
    int max_steps=1200, shrink_start=480, shrink_every=80, fog_reveal_steps=6;
    int max_ap=100, max_attn=100, body_r=400, boost_speed=380, wall_substep=250;
    int cast_interval=4, recharge=18, fire_cost=6, pulse_speed=1050, pulse_r=80;
    int ideal_range=6000, max_range=9000, pulse_dmg=4, pulse_imp=12, self_hit_age=3;
    int qb_cost=12, qb_cd=12, qb_speed=800, qb_travel=3;
    int guard_cost=10, guard_cd=24, guard_r=1000, guard_active=5, guard_post=2;
    int blade_cost=15, blade_cd=20, blade_pre=6, blade_active=2, blade_post=8;
    int blade_speed=600, blade_reach=1800, blade_dmg=22, blade_imp=35;
    int stagger=24, protection=4, hit_regen_wait=12, regen=3, active_floor=10;
    int direct_num=14, direct_den=10, fog_range=4000;
    int entity_limit=14;
};
struct Map {
    std::string id;
    int cell=500;
    std::vector<std::string> grid, waves;
    std::array<Vec,2> spawn{};
    std::vector<Vec> ffa_spawn;
    unsigned modes=1;
    int cols() const { return int(grid.front().size()); }
    int rows() const { return int(grid.size()); }
    char tile(int col, int row, int wave) const {
        if (col<0 || row<0 || col>=cols() || row>=rows()) return '~';
        char w = waves[row][col];
        return w!='.' && w-'0'<=wave ? '~' : grid[row][col];
    }
    char tile_at(Vec p, int wave) const {
        return p.x<0 || p.y<0 ? '~' : tile(p.x/cell,p.y/cell,wave);
    }
};
struct Action { int mx=0, my=0, act=0, ax=0, ay=0; };
struct ReconContact {
    Vec pos{};
    int flags=-1; // Low two bits: target seat. Bits 2 and 3: sampled QB/cast timer zero.
};
struct Unit {
    int seat=0, alive=1, x=0, y=0, vx=0, vy=0, aimx=1024, aimy=0, ap=100, attn=100;
    std::string mode="FREE";
    int ph=0, pc=0, cast_cd=0, rech_cd=0, qb_cd=0, guard_cd=0, melee_cd=0;
    int stagger_t=0, slow_t=0, guard_t=0, qb_iframe=0, seen_t=0, vis_mask=0;
    std::array<int,4> unit_seen_t{};
    int qb_chain_t=0, qb_stage=0;
    int group_mask=0, break_left=0, core_cd=0, beacon_t=0, reply_t=0, siphon_left=0, scan_t=-1;
    std::array<int,4> scan{}; // Last private recon sample: NE, SE, SW, NW.
    std::array<ReconContact,4> recon_contacts{};
    Vec pos() const { return {x,y}; }
    Vec aim() const { return {aimx,aimy}; }
};
struct Entity {
    int id=0, owner=0;
    std::string kind="PULSE_RIFLE";
    int flags=0, x=0, y=0, vx=0, vy=0, r=80, age=0, dist_traveled=0, bounces_left=0;
};
struct Event {
    int code=0, actor=-1, target=-1, entity_id=-1, x=0, y=0, dmg=0, imp=0, aux=-1, flags=0;
    std::string source_id="NONE";
    auto key() const {
        return std::tie(code,actor,target,entity_id,x,y,dmg,imp,aux,flags,source_id);
    }
};
struct Snapshot {
    int t=0, wave=-1;
    std::array<Unit,2> units{};
    std::vector<Entity> entities;
    std::vector<Event> events;
};

namespace geometry {
// The entry time is a fraction of one step; {2,1} denotes no contact.
struct Time {
    I64 n=2, d=1;
    bool valid() const { return 0<=n && n<=d; }
    bool before(Time other) const { return n*other.d < other.n*d; }
    bool equal(Time other) const { return n*other.d == other.n*d; }
};
inline void earlier(Time& best, Time test) {
    if (test.valid() && test.before(best)) best=test;
}
inline int floor_div(int a, int b) { return a>=0 ? a/b : -1-(-1-a)/b; }
inline Time circle(Vec offset, Vec motion, int radius, bool entry_only=false) {
    // Reject distant objects before squaring the cross product, including on custom maps.
    Vec end=offset+motion;
    if (std::min(offset.x,end.x)>radius || std::max(offset.x,end.x)<-radius ||
        std::min(offset.y,end.y)>radius || std::max(offset.y,end.y)<-radius) return {};
    const I64 c = dot(offset,offset)-I64(radius)*radius;
    const I64 b = dot(offset,motion);
    if (c<=0) {
        if (entry_only && (c<0 || b>=0)) return {};
        return {0,1};
    }
    const I64 a = dot(motion,motion);
    if (a==0 || b>=0) return {};
    // Equivalent to b*b-a*c but avoids subtracting two large positive terms.
    const I64 cross = I64(offset.x)*motion.y-I64(offset.y)*motion.x;
    const I64 disc = a*radius*radius-cross*cross;
    if (disc<0 || (entry_only && disc==0)) return {};
    Time contact{-b-isqrt(disc),a};
    return contact.valid() ? contact : Time{};
}

inline I64 box_distance_sq(Vec p, int x0, int y0, int x1, int y1) {
    Vec closest{std::clamp(p.x,x0,x1),std::clamp(p.y,y0,y1)};
    return dot(p-closest,p-closest);
}
inline void slab_face(Time& best, int a, int step, int edge,
                      int other, int other_step, int lo, int hi) {
    if (!step) return;
    Time time{I64(edge)-a,step};
    if (time.d<0) { time.n=-time.n; time.d=-time.d; }
    if (!time.valid()) return;
    I64 on_face = other*time.d+other_step*time.n;
    if (lo*time.d<=on_face && on_face<=hi*time.d) earlier(best,time);
}
// Sweeping a disc against a tile gives four offset faces plus rounded corners.
inline Time box(Vec p, Vec v, int r, int x0, int y0, int x1, int y1) {
    if (box_distance_sq(p,x0,y0,x1,y1)<=I64(r)*r) return {0,1};
    Time best;
    if (v.x) slab_face(best,p.x,v.x,v.x>0?x0-r:x1+r,p.y,v.y,y0,y1);
    if (v.y) slab_face(best,p.y,v.y,v.y>0?y0-r:y1+r,p.x,v.x,x0,x1);
    for (int x : {x0,x1})
        for (int y : {y0,y1}) earlier(best,circle(p-Vec{x,y},v,r));
    return best;
}
} // namespace geometry

class World {
public:
    bool done=false;
    int winner=-1;
    std::string reason;

    explicit World(Map map, Config cfg={}) : map_(std::move(map)), cfg_(cfg) {
        Snapshot& first=history_[0];
        for (int seat=0; seat<2; ++seat) {
            auto& u=first.units[seat];
            u.seat=seat; u.x=map_.spawn[seat].x; u.y=map_.spawn[seat].y;
            u.aimx=seat==0 ? 1024 : -1024;
            u.ap=cfg_.max_ap; u.attn=cfg_.max_attn;
        }
        prepare(first);
    }
    const Snapshot& now() const { return history_[tick_%history_.size()]; }
    const Snapshot& at(int t) const {
        if (t<0 || t>tick_ || tick_-t>=int(history_.size()))
            throw std::out_of_range("M1 snapshot outside observation history");
        return history_[t%history_.size()];
    }
    void advance(std::array<Action,2> actions, std::array<bool,2> forfeit={});

private:
    struct Timers {
        int cast=0, recharge=0, melee=0, qb=0, guard=0, regen=0;
        int stagger_end=0, protect_end=0, reveal_through=-1;
        bool blade_hit=false;
    };
    struct Intent {
        Vec move{};
        int fire_slot=-1;
        bool locked=false, pass_through=false, iframe=false, blade_active=false;
    };
    struct Hits {
        std::array<int,2> last_impact{{-1,-1}}, killer{{-1,-1}};
    };
    struct Contact {
        geometry::Time time{};
        int kind=3, id=-1; // ties: wall/boundary, shield, body, then object ID
        void consider(geometry::Time candidate, int type, int object) {
            if (!candidate.valid()) return;
            if (candidate.before(time) ||
                (candidate.equal(time) && std::tie(type,object)<std::tie(kind,id)))
                *this={candidate,type,object};
        }
    };
    Map map_;
    Config cfg_;
    std::array<Snapshot,10> history_{};
    std::array<Timers,2> timers_{};
    int tick_=0, next_id_=1;

    bool qb_move(const Unit& u) const {
        return u.mode=="QB" && u.ph>=1 && u.ph<=cfg_.qb_travel;
    }
    int guard_window(const Unit& u) const {
        return u.mode=="GUARD" && u.ph>=1 ? std::max(0,1+cfg_.guard_active-u.ph) : 0;
    }
    void prepare(Snapshot& s) {
        const auto delta=s.units[1].pos()-s.units[0].pos();
        const bool in_fog_range=dot(delta,delta)<=I64(cfg_.fog_range)*cfg_.fog_range;
        for (auto& u : s.units) {
            if (!u.alive) {
                // Every elimination path publishes the same inert terminal body.
                timers_[u.seat]={};
                u.vx=0; u.vy=0; u.mode="FREE"; u.ph=0; u.slow_t=0;
            }
            const Timers& tm=timers_[u.seat];
            auto remaining=[&](int ready) { return std::max(0,ready-s.t); };
            u.cast_cd=remaining(tm.cast); u.rech_cd=remaining(tm.recharge);
            u.qb_cd=remaining(tm.qb); u.guard_cd=remaining(tm.guard); u.melee_cd=remaining(tm.melee);
            u.stagger_t=u.mode=="STAGGER" ? remaining(tm.stagger_end) : 0;
            u.guard_t=guard_window(u); u.qb_iframe=qb_move(u);
            const int delay=8-2*std::min(4,u.attn/20);
            u.seen_t=std::max(u.seen_t,s.t-delay);
            const bool in_fog=map_.tile_at(u.pos(),s.wave)=='"';
            u.vis_mask=!u.alive ? 0 : in_fog && !in_fog_range && s.t>tm.reveal_through ? 1<<u.seat : 3;
        }
    }
    static void sort_stage(std::vector<Event>& events, std::size_t start) {
        std::sort(events.begin()+start,events.end(),[](const Event& a,const Event& b){return a.key()<b.key();});
    }
    void pay(Unit& u,int cost) const { u.attn-=std::min(cost,std::max(0,u.attn-cfg_.active_floor)); }
    Intent accept(Unit& u,const Action& act,std::vector<Event>& events);
    template<class Fn> void nearby_walls(Vec start,Vec end,int radius,int wave,Fn visit) const;
    bool blocked(Vec pos,int wave) const;
    Vec move(Vec pos,Vec delta,int wave) const;
    void separate(Snapshot& s,const std::array<Intent,2>& intent) const;
    void apply_hit(Unit& u,const Event& e,Hits& hits);
    void melee(Snapshot& s,const std::array<Intent,2>& intent,Hits& hits);
    void ranged(Snapshot& s,const std::array<Intent,2>& intent,Hits& hits);
    Contact pulse_contact(const Snapshot& s,const Entity& p,const std::array<Intent,2>& intent) const;
    void stagger(Snapshot& s,const Hits& hits);
    void eliminate(Snapshot& s,const std::array<Intent,2>& intent,const Hits& hits);
    void recover(Snapshot& s,const std::array<Intent,2>& intent);
    void finish(const Snapshot& s);
};

inline World::Intent World::accept(Unit& u,const Action& a,std::vector<Event>& events) {
    Intent intent;
    Timers& tm=timers_[u.seat];
    const bool cancel_guard=u.mode=="GUARD" && a.act==3 && tick_>=tm.qb;
    if (u.mode=="FREE" || cancel_guard) {
        if (a.ax || a.ay) {
            Vec aim=direction({a.ax,a.ay});
            u.aimx=aim.x; u.aimy=aim.y;
        }
        if (a.act==1 && tick_>=tm.cast && tick_>=tm.recharge) {
            pay(u,cfg_.fire_cost);
            intent.fire_slot=u.pc;
            u.pc=(u.pc+1)%3;
            if (u.pc) tm.cast=tick_+cfg_.cast_interval;
            else tm.recharge=tick_+cfg_.recharge;
        } else if (a.act==2 && tick_>=tm.melee) {
            pay(u,cfg_.blade_cost);
            tm.melee=tick_+cfg_.blade_cd; tm.blade_hit=false;
            u.mode="MELEE"; u.ph=0;
        } else if (a.act==3 && tick_>=tm.qb) {
            pay(u,cfg_.qb_cost);
            tm.qb=tick_+cfg_.qb_cd;
            u.mode="QB"; u.ph=0;
            events.push_back({2,u.seat,-1,-1,u.x,u.y,0,0,-1,0,"QB"});
        } else if (a.act==4 && tick_>=tm.guard) {
            pay(u,cfg_.guard_cost);
            tm.guard=tick_+cfg_.guard_cd;
            u.mode="GUARD"; u.ph=0;
        }
    }
    intent.locked=u.mode!="FREE";
    intent.iframe=qb_move(u);
    intent.pass_through=intent.iframe && u.ph<=2;
    intent.blade_active=u.mode=="MELEE" && u.ph>=cfg_.blade_pre && u.ph<cfg_.blade_pre+cfg_.blade_active;
    if (intent.iframe) intent.move=scale(u.aim(),cfg_.qb_speed,1024);
    else if (intent.blade_active) intent.move=scale(u.aim(),cfg_.blade_speed,1024);
    else if (u.mode=="FREE" || u.mode=="GUARD") {
        int speed=u.mode=="GUARD" ? cfg_.boost_speed/2 : cfg_.boost_speed;
        intent.move=scale(direction({a.mx,a.my}),speed,1024);
    }
    return intent;
}

template<class Fn> inline void World::nearby_walls(Vec start,Vec end,int radius,int wave,Fn visit) const {
    int c=map_.cell;
    int left=std::max(0,geometry::floor_div(std::min(start.x,end.x)-radius-1,c));
    int right=std::min(map_.cols()-1,geometry::floor_div(std::max(start.x,end.x)+radius,c));
    int top=std::max(0,geometry::floor_div(std::min(start.y,end.y)-radius-1,c));
    int bottom=std::min(map_.rows()-1,geometry::floor_div(std::max(start.y,end.y)+radius,c));
    for (int row=top; row<=bottom; ++row)
        for (int col=left; col<=right; ++col)
            if (map_.tile(col,row,wave)=='#') visit(col*c,row*c);
}
inline bool World::blocked(Vec p,int wave) const {
    const int c=map_.cell, r=cfg_.body_r;
    bool hit=false;
    nearby_walls(p,p,r,wave,[&](int x,int y) {
        if (geometry::box_distance_sq(p,x,y,x+c,y+c)<I64(r)*r) hit=true;
    });
    return hit;
}
inline Vec World::move(Vec pos,Vec delta,int wave) const {
    if (!delta.x && !delta.y) return pos;
    I64 sq=dot(delta,delta), len=isqrt(sq);
    if (len*len<sq) ++len;
    const int n=int((len+cfg_.wall_substep-1)/cfg_.wall_substep);
    Vec scheduled{};
    for (int i=1;i<=n;++i) {
        Vec next=scale(delta,i,n);
        Vec step=next-scheduled;
        scheduled=next;
        if (!blocked(pos+step,wave)) { pos=pos+step; continue; }
        // Slide on a blocked axis. Move up to the last safe millimetre on that axis.
        for (int axis=0;axis<2;++axis) {
            const int amount=axis==0 ? step.x : step.y;
            const int length=std::abs(amount);
            auto offset=[&](int mm) {
                int d=amount>=0 ? mm : -mm;
                return axis==0 ? Vec{d,0} : Vec{0,d};
            };
            int lo=0, hi=length;
            while (lo<hi) {
                int mid=(lo+hi+1)/2;
                if (blocked(pos+offset(mid),wave)) hi=mid-1;
                else lo=mid;
            }
            pos=pos+offset(lo);
        }
    }
    return pos;
}
inline void World::separate(Snapshot& s,const std::array<Intent,2>& intent) const {
    if (intent[0].pass_through || intent[1].pass_through) return;
    Vec delta=s.units[1].pos()-s.units[0].pos();
    I64 sq=dot(delta,delta);
    int diameter=2*cfg_.body_r;
    if (sq>=I64(diameter)*diameter) return;
    int overlap=diameter-int(isqrt(sq));
    Vec unit=sq ? direction(delta) : Vec{1024,0};
    for (auto& u : s.units) {
        int outward=u.seat==0 ? -(overlap/2) : overlap-overlap/2;
        Vec result=move(u.pos(),scale(unit,outward,1024),s.wave);
        u.x=result.x; u.y=result.y;
    }
}

inline void World::apply_hit(Unit& u,const Event& event,Hits& hits) {
    if (u.ap>0 && event.dmg>=u.ap) hits.killer[u.seat]=event.actor;
    u.ap=std::max(0,u.ap-event.dmg);
    if (event.imp>0) {
        Timers& tm=timers_[u.seat];
        u.attn=std::max(tick_<tm.protect_end ? 1 : 0,u.attn-event.imp);
        tm.regen=tick_+cfg_.hit_regen_wait;
        hits.last_impact[u.seat]=event.actor;
    }
}
inline void World::melee(Snapshot& s,const std::array<Intent,2>& intent,Hits& hits) {
    const std::size_t start=s.events.size();
    for (const Unit& attacker : s.units) {
        if (!intent[attacker.seat].blade_active || timers_[attacker.seat].blade_hit) continue;
        const Unit& target=s.units[1-attacker.seat];
        Vec offset=target.pos()-attacker.pos();
        if (dot(offset,offset)>I64(cfg_.blade_reach)*cfg_.blade_reach || !in_front(attacker.aim(),offset)) continue;
        bool direct=target.mode=="STAGGER";
        bool breaks=guard_window(target)>0 && in_front(target.aim(),attacker.pos()-target.pos());
        int damage=direct ? cfg_.blade_dmg*cfg_.direct_num/cfg_.direct_den : cfg_.blade_dmg;
        s.events.push_back({direct?8:3,attacker.seat,target.seat,-1,target.x,target.y,
                            damage,cfg_.blade_imp*(breaks?2:1),-1,0,"PULSE_BLADE"});
        if (breaks) s.events.push_back({6,attacker.seat,target.seat,-1,target.x,target.y,0,0,-1,0,"PULSE_BLADE"});
        timers_[attacker.seat].blade_hit=true;
    }
    sort_stage(s.events,start);
    for (std::size_t i=start;i<s.events.size();++i) {
        const Event& e=s.events[i];
        auto& u=s.units[e.target];
        if (e.code==6) { u.mode="FREE"; u.ph=0; }
        else apply_hit(u,e,hits);
    }
}

inline World::Contact World::pulse_contact(const Snapshot& s,const Entity& p,
                                          const std::array<Intent,2>& intent) const {
    Vec pos{p.x,p.y}, vel{p.vx,p.vy}, end=pos+vel;
    Contact hit;
    const int width=map_.cols()*map_.cell, height=map_.rows()*map_.cell;
    // Leaving the map discards the projectile, even when a body crossed its path outside.
    if (pos.x<0 || pos.y<0 || pos.x>=width || pos.y>=height) hit.consider({0,1},0,-1);
    if (end.x<0) hit.consider({pos.x,-vel.x},0,-1);
    if (end.y<0) hit.consider({pos.y,-vel.y},0,-1);
    if (end.x>=width) hit.consider({width-pos.x,vel.x},0,-1);
    if (end.y>=height) hit.consider({height-pos.y,vel.y},0,-1);
    nearby_walls(pos,end,p.r,s.wave,[&](int x,int y) {
        hit.consider(geometry::box(pos,vel,p.r,x,y,x+map_.cell,y+map_.cell),0,y/map_.cell*map_.cols()+x/map_.cell);
    });
    for (const Unit& u : s.units) {
        if (u.seat==p.owner && p.age<cfg_.self_hit_age) continue;
        Vec start=p.age==0 ? u.pos() : now().units[u.seat].pos();
        Vec rel=pos-start, motion=vel-(u.pos()-start);
        if (guard_window(u)>0) {
            auto t=geometry::circle(rel,motion,cfg_.guard_r+p.r,true);
            if (t.valid() && in_front(u.aim(),rel+scale(motion,t.n,t.d))) hit.consider(t,1,u.seat);
        }
        if (!intent[u.seat].iframe)
            hit.consider(geometry::circle(rel,motion,cfg_.body_r+p.r),2,u.seat);
    }
    return hit;
}
inline void World::ranged(Snapshot& s,const std::array<Intent,2>& intent,Hits& hits) {
    const std::size_t start=s.events.size();
    for (const Unit& u : s.units) {
        int slot=intent[u.seat].fire_slot;
        if (slot<0) continue;
        Vec muzzle=u.pos()+scale(u.aim(),cfg_.body_r,1024);
        Vec vel=scale(u.aim(),cfg_.pulse_speed,1024);
        Entity p;
        p.id=next_id_++; p.owner=u.seat; p.x=muzzle.x; p.y=muzzle.y;
        p.vx=vel.x; p.vy=vel.y; p.r=cfg_.pulse_r;
        auto owned=[&](const Entity& e){return e.owner==u.seat;};
        if (std::count_if(s.entities.begin(),s.entities.end(),owned)>=cfg_.entity_limit)
            s.entities.erase(std::find_if(s.entities.begin(),s.entities.end(),owned));
        s.entities.push_back(p);
        s.events.push_back({1,u.seat,-1,p.id,p.x,p.y,0,0,slot,0,p.kind});
        timers_[u.seat].reveal_through=tick_+cfg_.fog_reveal_steps;
    }
    // Survivors retain ID order. All contacts are collected before applying any hit.
    std::size_t count=0;
    for (const auto& p : s.entities) {
        Vec vel{p.vx,p.vy};
        // Fixed-loadout pulses fly straight. Measure once from the original muzzle
        // so oblique trajectories do not lose a fraction of a millimetre every tick.
        Vec traveled=scale(vel,p.age,1);
        Contact hit=pulse_contact(s,p,intent);
        if (!hit.time.valid()) {
            Entity& survivor=s.entities[count++];
            survivor=p; survivor.x+=p.vx; survivor.y+=p.vy;
            ++survivor.age;
            Vec total=traveled+vel;
            survivor.dist_traveled=int(isqrt(dot(total,total)));
            continue;
        }
        if (hit.kind==0) continue;
        Vec partial=scale(vel,hit.time.n,hit.time.d);
        Vec contact=Vec{p.x,p.y}+partial;
        Vec total=traveled+partial;
        int distance=int(isqrt(dot(total,total)));
        int damage=cfg_.pulse_dmg, impact=cfg_.pulse_imp, code=3;
        if (distance>cfg_.max_range) {
            code=4; damage=1; impact=0;
        } else if (distance>cfg_.ideal_range) {
            int den=5*(cfg_.max_range-cfg_.ideal_range);
            int num=den-3*(distance-cfg_.ideal_range);
            damage=damage*num/den;
            impact=impact*num/den;
        }
        if (hit.kind==1) { code=5; damage=0; impact/=5; }
        s.events.push_back({code,p.owner,hit.id,p.id,contact.x,contact.y,damage,impact,-1,0,p.kind});
    }
    s.entities.resize(count);
    sort_stage(s.events,start);
    for (std::size_t i=start;i<s.events.size();++i) {
        const Event& e=s.events[i];
        if (e.target>=0) apply_hit(s.units[e.target],e,hits);
    }
}

inline void World::stagger(Snapshot& s,const Hits& hits) {
    const std::size_t start=s.events.size();
    for (Unit& u : s.units) {
        if (hits.last_impact[u.seat]<0 || !u.ap || u.attn || u.mode=="STAGGER") continue;
        u.mode="STAGGER"; u.ph=0;
        timers_[u.seat].stagger_end=tick_+1+cfg_.stagger;
        s.events.push_back({7,-1,u.seat,-1,u.x,u.y,0,0,cfg_.stagger,0,"NONE"});
    }
    sort_stage(s.events,start);
}
inline void World::eliminate(Snapshot& s,const std::array<Intent,2>& intent,const Hits& hits) {
    const std::size_t start=s.events.size();
    int next=s.wave+1;
    if (next<6 && tick_==cfg_.shrink_start+next*cfg_.shrink_every) {
        s.wave=next;
        s.events.push_back({12,-1,-1,-1,0,0,0,0,next,0,"NONE"});
    }
    for (Unit& u : s.units) {
        bool depleted=u.ap==0;
        if (!depleted && (intent[u.seat].pass_through || map_.tile_at(u.pos(),s.wave)!='~')) continue;
        u.alive=0;
        // Fixed M1 equipment applies no knockback or gravity. Body separation is not a credited hit.
        s.events.push_back({depleted?11:10,depleted?hits.killer[u.seat]:-1,u.seat,-1,u.x,u.y,0,0,-1,0,"NONE"});
    }
    sort_stage(s.events,start);
}
inline void World::recover(Snapshot& s,const std::array<Intent,2>& intent) {
    for (Unit& u : s.units) {
        Timers& tm=timers_[u.seat];
        if (!u.alive) continue;
        if (u.mode=="STAGGER") {
            if (s.t==tm.stagger_end) {
                u.attn=cfg_.max_attn; u.mode="FREE"; u.ph=0;
                tm.protect_end=s.t+cfg_.protection;
            } else if (now().units[u.seat].mode=="STAGGER") {
                ++u.ph;
            }
            continue;
        }
        if (!intent[u.seat].locked && tick_>=tm.regen) {
            int regen=cfg_.regen*(map_.tile_at(u.pos(),s.wave)=='*' ? 2 : 1);
            u.attn=std::min(cfg_.max_attn,u.attn+regen);
        }
        if (u.mode=="FREE") continue;
        ++u.ph;
        if ((u.mode=="MELEE" && u.ph>=cfg_.blade_pre+cfg_.blade_active+cfg_.blade_post) ||
            (u.mode=="QB" && u.ph>=1+cfg_.qb_travel+1) ||
            (u.mode=="GUARD" && u.ph>=1+cfg_.guard_active+cfg_.guard_post)) {
            u.mode="FREE"; u.ph=0;
        }
    }
}
inline void World::finish(const Snapshot& s) {
    int alive=s.units[0].alive+s.units[1].alive;
    if (alive<2) {
        done=true;
        if (!alive) { winner=-1; reason="DOUBLE_KO"; return; }
        winner=s.units[0].alive ? 0 : 1;
        reason=s.units[1-winner].ap==0 ? "HP_KO" : "ABYSS";
    } else if (s.t>=cfg_.max_steps) {
        done=true;
        int diff=s.units[0].ap-s.units[1].ap;
        winner=diff==0 ? -1 : diff>0 ? 0 : 1;
        reason="TIME";
    }
}
inline void World::advance(std::array<Action,2> actions,std::array<bool,2> forfeit) {
    if (done) return;
    Snapshot& s=history_[(tick_+1)%history_.size()];
    s=now(); ++s.t; s.events.clear();
    if (forfeit[0] || forfeit[1]) {
        for (Unit& u : s.units) {
            u.vx=0; u.vy=0;
            if (forfeit[u.seat]) u.alive=0;
        }
        winner=forfeit[0] && forfeit[1] ? -1 : forfeit[0] ? 1 : 0;
        reason="FORFEIT"; done=true;
    } else {
        std::array<Intent,2> intent;
        for (Unit& u : s.units) intent[u.seat]=accept(u,actions[u.seat],s.events);
        for (Unit& u : s.units) {
            Vec p=move(u.pos(),intent[u.seat].move,s.wave);
            u.x=p.x; u.y=p.y;
        }
        separate(s,intent);
        for (Unit& u : s.units) {
            Vec motion=u.pos()-now().units[u.seat].pos();
            u.vx=motion.x; u.vy=motion.y;
        }
        Hits hits;
        melee(s,intent,hits);
        ranged(s,intent,hits);
        stagger(s,hits);
        eliminate(s,intent,hits);
        recover(s,intent);
        finish(s);
    }
    prepare(s); // Phase 1 of S(t+1), including the terminal snapshot.
    ++tick_;
}

} // namespace m1
