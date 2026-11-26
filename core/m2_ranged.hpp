#pragma once

#include "m2_ranged_geometry.hpp"
#include "m2_vm.hpp"

namespace m2 {

enum class Deployable { turret, recon, return_beacon };

namespace ballistics {
using M=Module;

inline bool ordinary(M k) {
    return k==M::PULSE_RIFLE || k==M::SHOTGUN_PELLET || k==M::MISSILE || k==M::BAZOOKA;
}
inline int radius(M k) {
    switch (k) {
        case M::SHOTGUN_PELLET: return 65;
        case M::BAZOOKA: return 140;
        case M::MISSILE: return 100;
        case M::PROX_MINE: return 160;
        case M::GRAV_WELL: return 180;
        case M::DRONE_POD: return 250;
        case M::PRISM_WALL: return 1250;
        case M::RAIL_BEAM: return 0;
        default: return 80;
    }
}
inline int modified_speed(int base,const Mods& mods) {
    for (int i=0;i<mods.high_impact;++i) base=base*75/100;
    for (int i=0;i<mods.high_vel;++i) base=base*145/100;
    return base;
}
inline int modified_range(int base,const Mods& mods,int chip_pct) {
    for (int i=0;i<mods.high_vel;++i) base=base*135/100;
    return base*chip_pct/100;
}
inline int modified_radius(int base,const Mods& mods) {
    for (int i=0;i<mods.high_impact;++i) base=base*3/2;
    return base;
}
inline int knockback(int base,const Mods& mods) {
    for (int i=0;i<mods.high_impact;++i) base=base*16/10;
    return base;
}
struct Particle : m1::Entity {
    Shot shot{};
    std::array<Shot,6> children{};
    int child_count=0, slot=-1, born=0, damage=0, impact=0, ideal=0, range=0;
    int range256=0, path256=0, hull=0, hit_mask=0, drone_mask=0, anchored_age=-1;
    int fuse_group=0, fuse_steps=0;
    bool drone_round=false, primary_round=false;
    Deployable deployable=Deployable::turret;
    int structure_bit() const { return 1<<(owner+4*int(deployable)); }
    Vec heading{};
    Vec pos() const { return {x,y}; }
    Vec velocity() const { return {vx,vy}; }
    void position(Vec to) { x=to.x; y=to.y; }
    void velocity(Vec to) { vx=to.x; vy=to.y; }
};

struct ContactValues {
    int code,damage,impact;
};
inline ContactValues contact_values(const Particle& p,int distance) {
    if (p.ideal && distance>p.range) return {4,1,0};
    ContactValues value{3,p.damage,p.impact};
    if (p.ideal && distance>p.ideal) {
        const int den=5*(p.range-p.ideal);
        const int num=den-3*(distance-p.ideal);
        value.damage=value.damage*num/den;
        value.impact=value.impact*num/den;
    }
    return value;
}

template<class Context> class Turn;
} // namespace ballistics

// The private per-entity state never goes into the history ring or the wire.
// Each owner has 14 reusable slots; IDs and the active list retain birth order.
class Ranged {
public:
    template<class Context> void step(Context& c,const std::array<const CastPlan*,4>& fire);
    int place_return(int owner,m1::Vec position,int limit) {
        const int slot=allocate(owner,Module::DRONE_POD,limit,Deployable::return_beacon);
        auto& marker=pool_[slot];
        marker.kind="RETURN_BEACON";
        marker.r=250;
        marker.hull=15;
        marker.position(position);
        return marker.id;
    }
    const m1::Entity* return_beacon(int id) const {
        const int slot=find_id(id);
        return slot<0 ? nullptr : &pool_[slot];
    }
    void retire_return(int id,std::vector<m1::Entity>& snapshot) {
        const int slot=find_id(id);
        if (slot>=0) erase(slot);
        const auto marker=std::find_if(snapshot.begin(),snapshot.end(),[&](const auto& entity){return entity.id==id;});
        if (marker!=snapshot.end()) snapshot.erase(marker);
    }
    template<class Predicate> void clear_projectiles(Predicate remove) {
        for (int i=count_-1;i>=0;--i) {
            const int slot=order_[i];
            if (remove(static_cast<const m1::Entity&>(pool_[slot]))) erase(slot);
        }
    }
    bool blocks_body(m1::Vec pos,int r) const {
        if (!prisms_) return false;
        for (int i=0;i<count_;++i) {
            const auto& wall=pool_[order_[i]];
            if (wall.shot.module!=Module::PRISM_WALL) continue;
            const auto offset=ballistics::prism_local(pos-wall.pos(),wall.heading);
            if (m1::geometry::box_distance_sq(offset,0,-1250,0,1250)<m1::I64(r)*r) return true;
        }
        return false;
    }

private:
    template<class> friend class ballistics::Turn;
    using Particle=ballistics::Particle;
    std::array<Particle,56> pool_{};
    std::array<int,56> order_{};
    int count_=0, next_id_=1, prisms_=0, drones_=0, wells_=0;

    void count_kind(Module kind,int delta) {
        if (kind==Module::PRISM_WALL) prisms_+=delta;
        if (kind==Module::DRONE_POD) drones_+=delta;
        if (kind==Module::GRAV_WELL) wells_+=delta;
    }
    void erase(int slot) {
        auto& p=pool_[slot];
        if (!p.id) return;
        count_kind(p.shot.module,-1);
        const auto end=order_.begin()+count_;
        const auto it=std::find(order_.begin(),end,slot);
        std::move(it+1,end,it);
        --count_;
        p.id=0;
    }
    int allocate(int owner,Module kind,int limit,Deployable deployable=Deployable::turret) {
        int owned=0, same=0, oldest=-1, bullet=-1, oldest_same=-1;
        for (int i=0;i<count_;++i) {
            const int slot=order_[i];
            const Particle& p=pool_[slot];
            if (p.owner!=owner) continue;
            ++owned;
            if (oldest<0) oldest=slot;
            if (bullet<0 && ballistics::ordinary(p.shot.module)) bullet=slot;
            if (p.shot.module==kind && p.deployable==deployable) {
                ++same;
                if (oldest_same<0) oldest_same=slot;
            }
        }
        if ((kind==Module::PRISM_WALL && same>=2) || (kind==Module::DRONE_POD && same>=1))
            erase(oldest_same);
        else if (owned>=std::clamp(limit,1,14))
            erase(bullet>=0 ? bullet : oldest);
        int slot=owner*14;
        while (pool_[slot].id) ++slot;
        pool_[slot]=Particle{};
        pool_[slot].id=next_id_++;
        pool_[slot].owner=owner;
        pool_[slot].shot.module=kind;
        pool_[slot].deployable=deployable;
        order_[count_++]=slot;
        count_kind(kind,1);
        return slot;
    }
    template<class Fn> void each_at_start(Fn fn) {
        // A callback can remove its own projectile, evict another, or reuse a
        // slot. A replacement gets its independent first movement next tick.
        std::array<std::pair<int,int>,56> entries{};
        const int end=count_;
        for (int i=0;i<end;++i) entries[i]={order_[i],pool_[order_[i]].id};
        for (int i=0;i<end;++i) {
            auto [slot,id]=entries[i];
            if (pool_[slot].id==id) fn(slot);
        }
    }
    void publish(std::vector<m1::Entity>& wire) const {
        wire.resize(count_);
        for (int i=0;i<count_;++i) wire[i]=pool_[order_[i]];
    }
    int find_id(int id) const {
        for (int i=0;i<count_;++i)
            if (pool_[order_[i]].id==id) return order_[i];
        return -1;
    }
};

namespace ballistics {

template<class Context> class Turn {
public:
    Turn(Context& c,Ranged& r) : c_(c), r_(r) {}

    void run(const std::array<const CastPlan*,4>& fires) {
        for (const auto& u:c_.s.units) {
            const CastPlan* plan=fires[u.seat];
            if (!plan || !plan->count) continue;
            emit_group(u.seat,plan->shots.data(),plan->count,-1,u.pos(),u.aim(),plan->first,true);
            c_.reveal(u.seat);
        }
        if (r_.drones_) r_.each_at_start([&](int slot) { drone_fire(r_.pool_[slot]); });
        for (size_t i=0;i<beams_.size();++i) trace_beam(beams_[i]);
        beams_.clear();
        collect_gravity();
        r_.each_at_start([&](int slot) { advance(slot); });
        for (const auto& beam:beams_) trace_beam(beam);
        for (int i=0;i<56;++i) {
            auto& p=r_.pool_[i];
            if (drone_damage_[i].first && drone_damage_[i].first==p.id) {
                p.hull-=drone_damage_[i].second;
                if (p.hull<=0) r_.erase(i);
            }
        }
        r_.publish(c_.s.entities);
        // The last surviving snapshot yields the sixth radar report. Remove the
        // runtime collider now, before the next step can target the old beacon.
        if (r_.drones_) for (int i=r_.count_-1;i>=0;--i) {
            const int slot=r_.order_[i];
            const auto& p=r_.pool_[slot];
            if (p.deployable==Deployable::recon && p.age>=60) r_.erase(slot);
        }
    }

private:
    static constexpr int clock_scale=65536;
    struct Beam { Particle ray; Vec aim; };
    Context& c_;
    Ranged& r_;
    std::vector<Beam> beams_;
    std::array<std::pair<int,int>,56> drone_damage_{};
    std::array<Vec,56> pulls_{};

    const m1::Unit* nearest(Vec origin,int owner,int range=0) const {
        const m1::Unit* best=nullptr;
        I64 distance=range ? I64(range)*range : std::numeric_limits<I64>::max();
        for (const auto& unit:c_.s.units) {
            if (!unit.alive || unit.seat==owner) continue;
            const Vec delta=unit.pos()-origin;
            const I64 d=m1::dot(delta,delta);
            if (d<distance || (d==distance && !best)) { best=&unit; distance=d; }
        }
        return best;
    }
    void initialize(Particle& p,const Shot& item,Vec origin,Vec heading,int source_slot) {
        p.shot=item;
        p.kind=name(item.module);
        p.flags=item.mods.flags;
        p.r=modified_radius(radius(item.module),item.mods);
        p.bounces_left=p.flags&F_RICOCHET ? 3 : 0;
        p.born=c_.tick;
        p.slot=source_slot;
        p.heading=heading;
        p.position(origin);
        const auto& base=payload_stats(item.module);
        p.damage=base.damage;
        p.impact=base.impact+impact_bonus(item);
        const int range_percent=source_slot==-2 ? 100 : c_.range_pct(p.owner);
        p.ideal=modified_range(base.ideal,item.mods,range_percent);
        p.range=modified_range(base.range,item.mods,range_percent);
        if (item.module==M::PHASE_ANCHOR) p.range=8000;
        if (item.module==M::PROX_MINE) p.range=2500;
        p.velocity(m1::scale(heading,modified_speed(base.speed,item.mods),1024));
        if (item.module==M::DRONE_POD) p.hull=p.deployable==Deployable::recon ? 15 : 25;
        if (p.deployable==Deployable::recon) p.kind="RECON_BEACON";
        if (source_slot==-2) {
            p.kind="REPLY_PULSE";
            p.damage=6;
            p.impact=18;
        }
    }
    int emit_group(int owner,const Shot* shots,int count,int parent,Vec origin,Vec aim,int source_slot,bool root) {
        int created=0;
        // A trigger can evict its own carrier during spawning. Callers provide
        // independent storage for child recipes before entering this function.
        for (int i=0;i<count;++i) {
            const Shot& shot=shots[i];
            if (shot.parent!=parent) continue;
            const M k=shot.module;
            const Vec branch=m1::direction(rotate(aim,shot.angle));
            Vec muzzle=root ? origin+m1::scale(aim,c_.cfg.body_r,1024) : origin;
            if (k==M::DRONE_POD) muzzle=origin;
            if (k==M::PRISM_WALL) muzzle=origin+m1::scale(branch,1500,1024);
            const int fuse_group=r_.next_id_;
            for (int pellet=0;pellet<pellet_count(k);++pellet) {
                const Vec heading=k==M::SHOTGUN_PELLET ? m1::direction(rotate(branch,(pellet-1)*8)) : branch;
                if (k==M::RAIL_BEAM) {
                    Particle ray;
                    ray.id=r_.next_id_++; ray.owner=owner;
                    initialize(ray,shot,muzzle,heading,source_slot);
                    record_fire(ray);
                    beams_.push_back({std::move(ray),heading});
                    ++created;
                    continue;
                }
                const auto deployable=source_slot==-3 ? Deployable::recon : Deployable::turret;
                const int slot=r_.allocate(owner,k,c_.cfg.entity_limit,deployable);
                auto& p=r_.pool_[slot];
                initialize(p,shot,muzzle,heading,source_slot);
                p.primary_round=root && source_slot>=0;
                if (shot.trigger!=M::EMPTY) {
                    for (int j=0;j<count;++j)
                        if (shots[j].parent==i) {
                            auto child=shots[j];
                            child.parent=-1;
                            p.children[p.child_count++]=child;
                            p.fuse_group=fuse_group;
                            p.fuse_steps=trigger_releases(k,shot.trigger,child.module)==2 ? 3 : 1;
                        }
                }
                record_fire(p);
                if (k==M::PRISM_WALL) {
                    const Vec end=muzzle+m1::scale(perpendicular(heading),1250,1024);
                    c_.s.events.push_back({13,owner,-1,p.id,end.x,end.y,0,0,-1,p.flags,p.kind});
                }
                ++created;
            }
        }
        return created;
    }
    void record_fire(const Particle& p) {
        c_.s.events.push_back({1,p.owner,-1,p.id,p.x,p.y,0,0,p.slot,p.flags,p.kind});
    }
    void trigger(Particle& p,M type,Vec position,Vec direction) {
        const int step=type==M::TRIG_TRAIL && p.age>=12 ? 2 : 1;
        if (p.shot.trigger!=type || !(p.fuse_steps&step)) return;
        const int owner=p.owner,id=p.id,flags=p.flags,source=p.slot;
        const auto children=p.children;
        const int count=p.child_count;
        // Shotgun pellets share each paid release. Retiring or evicting one
        // sibling must never refund the others or consume a second trail pulse.
        for (int i=0;i<r_.count_;++i) {
            auto& sibling=r_.pool_[r_.order_[i]];
            if (sibling.fuse_group!=p.fuse_group) continue;
            sibling.fuse_steps&=~step;
            if (!sibling.fuse_steps) sibling.flags&=~F_TRIGGER;
        }
        if (!direction.x && !direction.y) direction=p.heading;
        const int born=emit_group(owner,children.data(),count,-1,position,m1::direction(direction),source,false);
        c_.s.events.push_back({9,owner,-1,id,position.x,position.y,0,0,born,flags,std::string(name(type))});
    }
    void drone_fire(Particle& drone) {
        if (drone.shot.module!=M::DRONE_POD || drone.deployable!=Deployable::turret || (drone.age+1)%14) return;
        const auto* target=nearest(drone.pos(),drone.owner,drone.range);
        if (!target) return;
        const Vec heading=m1::direction(target->pos()-drone.pos());
        const Vec muzzle=drone.pos()+m1::scale(heading,drone.r+80,1024);
        const int owner=drone.owner, source=drone.slot, range=drone.range;
        const int slot=r_.allocate(owner,M::PULSE_RIFLE,c_.cfg.entity_limit);
        auto& p=r_.pool_[slot];
        Shot item; item.module=M::PULSE_RIFLE;
        initialize(p,item,muzzle,heading,source);
        p.drone_round=true;
        p.damage=4; p.impact=10; p.ideal=0; p.range=range;
        record_fire(p);
    }
    void collect_gravity();
    void well_effects(Particle& p);
    void trace_beam(const Beam& beam);
    void advance(int slot);
    void flight(int slot);
    void explode(const Particle& p,Vec center,int blocked);
    void hit(const Particle& p,int target,Vec position,int distance,bool shield);
    void hurt_drone(int slot,const Particle& source,int distance);
    Contact contact(const Particle& p,Vec origin,Vec velocity,int elapsed,int duration,int excluded,
                    bool beam=false,int skip_drones=0) const;
    void anchor(const Particle& p);
};
} // namespace ballistics

template<class Context> inline void Ranged::step(Context& c,const std::array<const CastPlan*,4>& fires) {
    ballistics::Turn<Context>(c,*this).run(fires);
}
} // namespace m2

#include "m2_ranged_flight.hpp"
