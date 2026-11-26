#pragma once
// Included by m2_ranged.hpp after the fixed-size entity store and turn context.

namespace m2::ballistics {

template<class C> Contact Turn<C>::contact(const Particle& p,Vec origin,Vec velocity,int elapsed,
                                            int duration,int excluded,bool beam,int skip_drones) const {
    Contact hit;
    const M kind=p.shot.module;
    const int radius=kind==M::PHASE_ANCHOR ? std::max(p.r,c_.cfg.body_r) : p.r;
    terrain_contact(c_.map,c_.s.wave,origin,velocity,radius,hit);
    if (r_.prisms_ || r_.drones_) {
        for (int i=0;i<r_.count_;++i) {
            const auto& object=r_.pool_[r_.order_[i]];
            if (object.id==p.id) continue;
            if (object.shot.module==M::PRISM_WALL) {
                const Vec local=prism_local(origin-object.pos(),object.heading);
                const Vec motion=prism_local(velocity,object.heading);
                const Time t=m1::geometry::box(local,motion,radius,0,-1250,0,1250);
                if (!t.valid()) continue;
                const Vec normal=prism_normal(origin+m1::scale(velocity,t.n,t.d)-object.pos(),object.heading,velocity);
                if (t.n || m1::dot(velocity,normal)<0) hit.consider(t,Surface::prism,object.id,normal);
            } else if (object.shot.module==M::DRONE_POD && !(skip_drones&object.structure_bit()) &&
                       (object.owner!=p.owner || p.age>=c_.cfg.self_hit_age)) {
                hit.consider(m1::geometry::circle(origin-object.pos(),velocity,radius+object.r),Surface::drone,object.id);
            }
        }
    }
    for (const auto& unit:c_.s.units) {
        if (!unit.alive || (excluded&(1<<unit.seat)) || (unit.seat==p.owner && p.age<c_.cfg.self_hit_age))
            continue;
        // A newly fired root or an instant beam sees the final pose. A child
        // present in the previous snapshot already participates in relative CCD.
        const Vec previous=beam || p.born==c_.tick ? unit.pos() : c_.prev.units[unit.seat].pos();
        const Vec movement=unit.pos()-previous;
        const Vec relative=origin-(previous+m1::scale(movement,elapsed,clock_scale));
        const Vec motion=velocity-m1::scale(movement,duration,clock_scale);
        if (!beam && kind!=M::GRAV_WELL && c_.guard(unit.seat)>0) {
            const Time shield=m1::geometry::circle(relative,motion,c_.cfg.guard_r+p.r,true);
            if (shield.valid() && m1::in_front(unit.aim(),relative+m1::scale(motion,shield.n,shield.d)))
                hit.consider(shield,Surface::shield,unit.seat);
        }
        if (beam || !c_.iframe(unit.seat))
            hit.consider(m1::geometry::circle(relative,motion,c_.cfg.body_r+radius),Surface::body,unit.seat);
    }
    return hit;
}

template<class C> void Turn<C>::hit(const Particle& p,int target,Vec position,int distance,bool shield) {
    const auto value=contact_values(p,distance);
    c_.hit({shield?5:value.code,p.owner,target,p.id,position.x,position.y,shield?0:value.damage,value.impact,-1,p.flags,p.kind},
           distance,p.slot==-2 ? 18 : p.drone_round ? 10 : payload_stats(p.shot.module).impact,0,false);
    if (shield && value.code!=4 && p.primary_round && p.owner!=target &&
        (p.shot.module==M::PULSE_RIFLE || p.shot.module==M::MISSILE || p.shot.module==M::SHOTGUN_PELLET))
        c_.primary_block(target);
}

template<class C> void Turn<C>::hurt_drone(int slot,const Particle& source,int distance) {
    if (slot<0) return;
    auto& entry=drone_damage_[slot];
    if (entry.first!=r_.pool_[slot].id) entry={r_.pool_[slot].id,0};
    const auto value=contact_values(source,distance);
    entry.second+=value.code==4 ? 1 : source.slot==-2 ? value.damage : c_.structure_damage(source.owner,value.damage);
}

template<class C> void Turn<C>::explode(const Particle& p,Vec center,int blocked) {
    const bool rocket=p.shot.module==M::BAZOOKA;
    const int blast=modified_radius(rocket ? 1600 : 1500,p.shot.mods);
    const I64 reach=I64(blast)*blast;
    for (const auto& u:c_.s.units) {
        if (!u.alive || (u.seat==p.owner && p.age<c_.cfg.self_hit_age)) continue;
        const Vec delta=u.pos()-center;
        if (m1::dot(delta,delta)>reach && u.seat!=blocked) continue;
        const bool guard=u.seat==blocked || (c_.guard(u.seat)>0 &&
            m1::dot(delta,delta)>=I64(c_.cfg.guard_r)*c_.cfg.guard_r && m1::in_front(u.aim(),center-u.pos()));
        hit(p,u.seat,center,p.dist_traveled,guard);
        if (rocket && !guard) {
            const Vec away=delta.x || delta.y ? m1::direction(delta) : p.heading;
            c_.force(p.owner,u.seat,m1::scale(away,knockback(1400,p.shot.mods),1024));
        }
    }
    if (r_.drones_) for (int i=0;i<r_.count_;++i) {
        const int slot=r_.order_[i];
        const auto& drone=r_.pool_[slot];
        if (drone.shot.module==M::DRONE_POD && (drone.owner!=p.owner || p.age>=c_.cfg.self_hit_age) &&
            m1::dot(drone.pos()-center,drone.pos()-center)<=reach) hurt_drone(slot,p,p.dist_traveled);
    }
}

template<class C> void Turn<C>::collect_gravity() {
    if (!r_.wells_) return;
    for (int i=0;i<r_.count_;++i) {
        const auto& well=r_.pool_[r_.order_[i]];
        if (well.shot.module!=M::GRAV_WELL) continue;
        const int radius=modified_radius(2600,well.shot.mods);
        for (int j=0;j<r_.count_;++j) {
            const int slot=r_.order_[j];
            const auto& p=r_.pool_[slot];
            if (!ordinary(p.shot.module) || p.shot.module==M::BAZOOKA) continue;
            const Vec attraction=well.pos()-p.pos();
            if (m1::dot(attraction,attraction)<=I64(radius)*radius)
                pulls_[slot]=pulls_[slot]+m1::scale(m1::direction(attraction),120,1024);
        }
    }
}

template<class C> void Turn<C>::well_effects(Particle& p) {
    const int radius=modified_radius(2600,p.shot.mods);
    for (const auto& u:c_.s.units) {
        if (!u.alive || (u.seat==p.owner && p.age<c_.cfg.self_hit_age)) continue;
        const Vec attraction=p.pos()-u.pos();
        const I64 d=m1::dot(attraction,attraction);
        if (d>I64(radius)*radius) continue;
        if (!(p.hit_mask&(1<<u.seat))) {
            hit(p,u.seat,u.pos(),p.dist_traveled,false);
            p.hit_mask|=1<<u.seat;
        }
        const int pull=std::min(length(attraction),knockback(180,p.shot.mods));
        if (pull) c_.force(p.owner,u.seat,m1::scale(m1::direction(attraction),pull,1024));
    }
}

template<class C> void Turn<C>::trace_beam(const Beam& beam) {
    const Particle& p=beam.ray;
    const Vec origin=p.pos(), motion=m1::scale(beam.aim,p.range,1024);
    Vec end=origin+motion;
    int excluded=0, skip_drones=0;
    // Rescan the same complete segment after removing a penetrated target
    // from the candidate set. Terrain always limits damage and clearance.
    for (int n=0;n<13;++n) {
        const Contact next=contact(p,origin,motion,0,clock_scale,excluded,true,skip_drones);
        if (!next.time.valid()) break;
        const Vec at=origin+m1::scale(motion,next.time.n,next.time.d);
        if (next.surface==Surface::body) {
            hit(p,next.object,at,length(at-origin),false);
            if (p.flags&F_PIERCE) { excluded|=1<<next.object; continue; }
        } else if (next.surface==Surface::drone) {
            const int slot=r_.find_id(next.object);
            hurt_drone(slot,p,length(at-origin));
            if (p.flags&F_PIERCE) { skip_drones|=r_.pool_[slot].structure_bit(); continue; }
        }
        end=at;
        break;
    }
    for (int i=r_.count_-1;i>=0;--i) {
        const int slot=r_.order_[i];
        const auto& other=r_.pool_[slot];
        if (other.owner==p.owner || !ordinary(other.shot.module)) continue;
        if (m1::geometry::circle(origin-other.pos(),end-origin,other.r).valid()) r_.erase(slot);
    }
    c_.s.events.push_back({13,p.owner,-1,p.id,end.x,end.y,0,0,-1,p.flags,p.kind});
}

template<class C> void Turn<C>::anchor(const Particle& p) {
    c_.teleport(p.owner,p.pos(),p.id);
}

template<class C> void Turn<C>::advance(int slot) {
    Particle& p=r_.pool_[slot];
    const int id=p.id;
    const M kind=p.shot.module;
    if (kind==M::DRONE_POD || kind==M::PRISM_WALL) {
        ++p.age;
        if (p.deployable==Deployable::turret && p.age>=(kind==M::DRONE_POD ? 80 : 50)) r_.erase(slot);
        return;
    }
    if (kind!=M::GRAV_WELL && p.hit_mask) {
        for (const auto& u:c_.prev.units) {
            const Vec d=p.pos()-u.pos();
            const int separation=c_.cfg.body_r+p.r+1;
            if (m1::dot(d,d)>I64(separation)*separation) p.hit_mask&=~(1<<u.seat);
        }
    }
    if (p.drone_mask) {
        int touching=0;
        for (int i=0;i<r_.count_;++i) {
            const auto& other=r_.pool_[r_.order_[i]];
            if (other.shot.module==M::DRONE_POD && (p.drone_mask&other.structure_bit()) &&
                length(p.pos()-other.pos())<=p.r+other.r+1) touching|=other.structure_bit();
        }
        p.drone_mask=touching;
    }
    if (p.anchored_age<0) {
        if (kind==M::MISSILE) {
            const auto* target=nearest(p.pos(),p.owner);
            const int speed=modified_speed(480+std::min(p.age,10)*20,p.shot.mods);
            if (target) p.velocity(steer(p.velocity(),target->pos()-p.pos(),3,speed));
            else p.velocity(m1::scale(m1::direction(p.velocity()),speed,1024));
        }
        if (pulls_[slot].x || pulls_[slot].y) {
            const int speed=length(p.velocity());
            p.velocity(m1::scale(m1::direction(p.velocity()+pulls_[slot]),speed,1024));
        }
        flight(slot);
        if (p.id!=id) return;
    }
    if (kind==M::GRAV_WELL) well_effects(p);
    if (kind==M::PROX_MINE && p.anchored_age>=0) {
        const int radius=modified_radius(1500,p.shot.mods);
        for (const auto& u:c_.s.units) {
            if (!u.alive || (u.seat==p.owner && p.age<c_.cfg.self_hit_age)) continue;
            const Vec delta=u.pos()-p.pos();
            if (m1::dot(delta,delta)>I64(radius)*radius) continue;
            const Particle blast=p;
            trigger(p,M::TRIG_IMPACT,p.pos(),p.heading);
            explode(blast,blast.pos(),-1);
            if (p.id==id) r_.erase(slot);
            return;
        }
    }
    ++p.age;
    const Vec direction=(p.vx || p.vy) ? p.velocity() : p.heading;
    if (p.age==10) trigger(p,M::TRIG_TIMER,p.pos(),direction);
    if (p.id!=id) return;
    if (p.age==6 || p.age==12) trigger(p,M::TRIG_TRAIL,p.pos(),m1::scale(direction,-1,1));
    if (p.id!=id) return;
    if (kind==M::PHASE_ANCHOR && p.age>=7) { anchor(p); r_.erase(slot); }
    else if ((kind==M::GRAV_WELL && p.age>=40) ||
             (kind==M::PROX_MINE && p.anchored_age>=0 && p.age-p.anchored_age>=50))
        r_.erase(slot);
}

template<class C> void Turn<C>::flight(int slot) {
    auto& p=r_.pool_[slot];
    const int id=p.id;
    const M kind=p.shot.module;
    const bool hard_range=p.range && !p.ideal;
    int elapsed=0;
    int crossed=kind==M::GRAV_WELL ? 0 : p.hit_mask;
    // A segment can cross four bodies, eight structures and bounce three times.
    for (int segment=0;segment<16 && elapsed<clock_scale;++segment) {
        int duration=clock_scale-elapsed;
        Vec motion=m1::scale(p.velocity(),duration,clock_scale);
        const int remaining=p.range*256-p.path256;
        const int leg=length256(motion);
        const bool ends=hard_range && remaining<=leg;
        if (ends && leg>0) {
            duration=int(I64(duration)*std::max(0,remaining)/leg);
            motion=m1::scale(motion,std::max(0,remaining),leg);
        }
        const Contact touch=contact(p,p.pos(),motion,elapsed,duration,crossed,false,p.drone_mask);
        const Vec travel=touch.time.valid() ? m1::scale(motion,touch.time.n,touch.time.d) : motion;
        p.position(p.pos()+travel);
        const int moved=length256(travel);
        p.range256+=moved;
        p.path256+=moved;
        p.dist_traveled=p.range256/256;
        if (!touch.time.valid()) {
            if (!ends) return;
            if (kind==M::PROX_MINE) {
                p.velocity({});
                p.anchored_age=p.age+1;
                return;
            }
            if (kind==M::BAZOOKA) explode(p,p.pos(),-1);
            if (kind==M::PHASE_ANCHOR) anchor(p);
            r_.erase(slot);
            return;
        }
        elapsed+=int(I64(duration)*touch.time.n/touch.time.d);
        const bool wall=touch.surface==Surface::wall || touch.surface==Surface::prism;
        const bool shield=touch.surface==Surface::shield;
        const bool drone=touch.surface==Surface::drone;
        const bool body=touch.surface==Surface::body;
        if (touch.surface==Surface::boundary) {
            if (kind==M::PHASE_ANCHOR) anchor(p);
            r_.erase(slot);
            return;
        }
        const Vec bounce=wall ? reflected(p.velocity(),touch.normal) : p.velocity();
        // Effects at the contact still settle if spawning its children fills
        // the cap and evicts the carrier itself.
        const Particle before=p;
        if (!shield || touch.object!=p.owner) trigger(p,M::TRIG_IMPACT,p.pos(),bounce);
        if (wall && before.bounces_left>0) {
            if (p.id!=id) return;
            p.velocity(bounce);
            p.heading=m1::direction(bounce);
            --p.bounces_left;
            p.impact+=bounce_bonus(p.shot);
            p.dist_traveled=0;
            p.range256=0;
            continue;
        }
        const bool penetrate=(body || drone) && (before.flags&F_PIERCE);
        if ((kind==M::BAZOOKA || (kind==M::PROX_MINE && !wall)) && !penetrate) {
            explode(before,before.pos(),shield ? touch.object : -1);
        } else if ((body || shield) && kind!=M::GRAV_WELL && kind!=M::PHASE_ANCHOR) {
            hit(before,touch.object,before.pos(),before.dist_traveled,shield);
        } else if (drone && kind!=M::PHASE_ANCHOR) {
            hurt_drone(r_.find_id(touch.object),before,before.dist_traveled);
        }
        if (kind==M::PHASE_ANCHOR && !penetrate) {
            anchor(before);
        }
        if (p.id!=id) return;
        if (wall && (kind==M::GRAV_WELL || kind==M::PROX_MINE)) {
            p.velocity({});
            p.anchored_age=p.age+1;
            return;
        }
        if (penetrate || ((body || drone) && kind==M::GRAV_WELL)) {
            if (body) {
                crossed|=1<<touch.object;
                if (kind!=M::GRAV_WELL) p.hit_mask|=1<<touch.object;
            } else {
                const int target=r_.find_id(touch.object);
                if (target>=0) p.drone_mask|=r_.pool_[target].structure_bit();
            }
            continue;
        }
        r_.erase(slot);
        return;
    }
}

} // namespace m2::ballistics
