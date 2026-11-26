#pragma once
// Definitions for active firmware. Timers live with the owner, never on a projectile.
namespace m2 {

inline constexpr int breaker_limit=3;
inline constexpr int breaker_cooldown=140;

inline void World::core_status(Unit& u,int t) const {
    const auto& tm=timers_[u.seat];
    const auto& kit=kits_[u.seat];
    u.group_mask=tm.groups;
    u.break_left=u.alive && has(kit,Os::CIRCUIT_BREAKER) ? breaker_limit-tm.breaker_used : 0;
    u.siphon_left=u.alive && has(kit,Os::VAMP_SIPHON) ? 4-tm.siphon_used : 0;
    u.core_cd=std::max(0,tm.core_ready-t);
    if (!has(kit,Os::RECON_BEACON)) u.beacon_t=std::max(0,tm.return_end-t);
    u.reply_t=std::max(0,tm.reply_end-t);
}

inline void World::fire_group(Unit& u,int pc,Step& step,std::vector<Event>& events) {
    auto& tm=timers_[u.seat];
    if (pc<0 || pc>=kits_[u.seat].cap || !(tm.groups&(1<<pc))) return;
    const auto& plan=plans_[u.seat][pc];
    const int surcharge=pc==u.pc ? 0 : 4;
    const int cost=plan.cost+surcharge;
    if (!plan.count || u.attn-cfg_.active_floor<cost) return;
    u.attn-=cost;
    if (surcharge)
        events.push_back({14,u.seat,-1,-1,u.x,u.y,0,0,surcharge,pc,"FIRE_CONTROL"});
    if (plan.discount)
        events.push_back({14,u.seat,-1,-1,u.x,u.y,0,0,plan.discount,pc,"KV_COMPRESS"});
    tm.groups &= ~(1<<pc);
    const bool exhausted=tm.groups==0;
    if (exhausted) tm.groups=tm.all_groups;
    u.pc=0;
    while (!(tm.groups&(1<<u.pc))) ++u.pc;
    if (exhausted)
        tm.recharge=tick_+plan.windup+recharge_steps(u.seat);
    else
        tm.cast=tick_+plan.windup+cfg_.cast_interval;
    if (plan.windup) {
        tm.plan_slot=pc; u.mode="CAST_LOCK"; u.ph=0;
        events.push_back({14,u.seat,-1,-1,u.x,u.y,0,0,plan.windup,0,"CAST_CHARGE"});
    } else {
        step.fire[u.seat]=&plan;
        step.intent[u.seat].light_fire=true;
    }
}

inline void World::primary_block(Snapshot& s,int seat) {
    auto& tm=timers_[seat];
    if (!has(kits_[seat],Os::PARRY_REPLY) || tm.reply_end>tick_) return;
    tm.reply_end=tick_+1+12;
    const auto& u=s.units[seat];
    s.events.push_back({14,seat,-1,-1,u.x,u.y,0,0,12,0,"PARRY_READY"});
}

inline void World::core_action(Unit& u,const m1::Action&,Step& step,std::vector<Event>& events) {
    const auto& kit=kits_[u.seat];
    auto& tm=timers_[u.seat];
    auto& in=step.intent[u.seat];
    if (has(kit,Os::CIRCUIT_BREAKER)) {
        const bool preparing=(u.mode=="MELEE" && u.ph<stats_[u.seat].melee_pre) ||
            (u.mode=="CAST_LOCK" && tm.plan_slot>=0 && u.ph<plans_[u.seat][tm.plan_slot].windup);
        if (!preparing || tm.breaker_used>=breaker_limit || tick_<tm.core_ready) return;
        ++tm.breaker_used;
        tm.core_ready=tick_+breaker_cooldown;
        tm.plan_slot=-1;
        u.mode="CANCEL_RECOVERY"; u.ph=0;
        events.push_back({14,u.seat,-1,-1,u.x,u.y,0,0,breaker_limit-tm.breaker_used,0,"CIRCUIT_BREAKER"});
        return;
    }
    if (u.mode!="FREE") return;
    if (has(kit,Os::FIRE_CONTROL)) {
        if (tm.groups==tm.all_groups || tick_<tm.cast || tick_<tm.recharge) return;
        const int skipped=tm.groups;
        const int recharge=recharge_steps(u.seat);
        tm.groups=tm.all_groups;
        u.pc=0;
        while (!(tm.groups&(1<<u.pc))) ++u.pc;
        tm.recharge=tick_+recharge;
        events.push_back({14,u.seat,-1,-1,u.x,u.y,0,0,recharge,skipped,"FIRE_RELOAD"});
    } else if (has(kit,Os::RETURN_BEACON)) {
        if (tick_<tm.return_end) {
            in.recall=true;
        } else {
            if (tick_<tm.core_ready || u.attn<cfg_.active_floor+8 ||
                map_.tile_at(u.pos(),now().wave)=='~' || blocked(u.pos(),now().wave)) return;
            u.attn-=8;
            tm.return_end=tick_+31;
            tm.core_ready=tick_+60;
            tm.return_id=ranged_.place_return(u.seat,u.pos(),cfg_.entity_limit);
            events.push_back({14,u.seat,-1,tm.return_id,u.x,u.y,0,0,30,0,"RETURN_BEACON"});
        }
    } else if (has(kit,Os::PARRY_REPLY)) {
        if (tick_>=tm.reply_end) return;
        static const CastPlan reply=[] {
            CastPlan p; p.first=-2; p.count=1; p.shots[0].module=Module::PULSE_RIFLE; return p;
        }();
        tm.reply_end=0;
        step.fire[u.seat]=&reply;
        events.push_back({14,u.seat,-1,-1,u.x,u.y,0,0,0,0,"PARRY_REPLY"});
    } else if (has(kit,Os::RECON_BEACON)) {
        if (tick_<tm.core_ready || u.attn<cfg_.active_floor+8) return;
        static const CastPlan recon=[] {
            CastPlan p; p.first=-3; p.count=1; p.shots[0].module=Module::DRONE_POD; return p;
        }();
        u.attn-=8; tm.core_ready=tick_+100;
        u.scan_t=-1; u.scan={}; u.recon_contacts={};
        step.fire[u.seat]=&recon;
    } else return;
    in.core_action=true;
}

inline void World::recall_beacons(Snapshot& s,const Step& step) {
    // Occupancy is sampled once so simultaneous returns do not depend on seat order.
    std::array<bool,4> available{};
    std::array<Vec,4> destinations{};
    int wave=s.wave;
    if (wave<5 && tick_==cfg_.shrink_start+(wave+1)*cfg_.shrink_every) ++wave;
    const I64 clearance=I64(2*cfg_.body_r)*(2*cfg_.body_r);
    for (const auto& u:s.units) {
        if (!step.intent[u.seat].recall || !u.alive || u.ap<=0 || u.mode!="FREE") continue;
        const auto* marker=ranged_.return_beacon(timers_[u.seat].return_id);
        if (!marker) continue;
        const Vec pos{marker->x,marker->y};
        const auto delta=pos-u.pos();
        if (m1::dot(delta,delta)>5000LL*5000 || map_.tile_at(pos,wave)=='~' || blocked(pos,wave)) continue;
        destinations[u.seat]=pos;
        available[u.seat]=true;
        for (const auto& other:s.units) {
            if (!other.alive || other.ap<=0 || other.seat==u.seat) continue;
            const auto offset=pos-other.pos();
            if (m1::dot(offset,offset)<clearance) available[u.seat]=false;
        }
    }
    const auto candidates=available;
    for (auto& u:s.units) {
        if (!step.intent[u.seat].recall) continue;
        auto& tm=timers_[u.seat];
        if (available[u.seat]) {
            for (const auto& other:s.units) {
                if (!candidates[other.seat] || u.seat==other.seat) continue;
                const auto offset=destinations[u.seat]-destinations[other.seat];
                if (m1::dot(offset,offset)<clearance) available[u.seat]=false;
            }
            if (available[u.seat]) {
                u.x=destinations[u.seat].x; u.y=destinations[u.seat].y;
                const auto delta=u.pos()-now().units[u.seat].pos(); u.vx=delta.x; u.vy=delta.y;
            }
        }
        tm.return_end=0;
        s.events.push_back({14,u.seat,-1,tm.return_id,u.x,u.y,0,0,int(available[u.seat]),0,"RETURN_RECALL"});
    }
}

inline void World::retire_return_beacons(Snapshot& s) {
    for (const auto& u:s.units) {
        auto& tm=timers_[u.seat];
        if (!tm.return_id) continue;
        const auto* marker=ranged_.return_beacon(tm.return_id);
        if (!marker || !u.alive || tm.return_end<=s.t || map_.tile_at({marker->x,marker->y},s.wave)=='~') {
            ranged_.retire_return(tm.return_id,s.entities);
            tm.return_id=0;
            tm.return_end=0;
        }
    }
}

inline void World::scan_beacons(Snapshot& s) {
    for (auto& u:s.units)
        if (has(kits_[u.seat],Os::RECON_BEACON)) u.beacon_t=0;
    for (const auto& detector:s.entities) {
        if (detector.kind!="RECON_BEACON") continue;
        auto& owner=s.units[detector.owner];
        if (!owner.alive) continue;
        owner.beacon_t=std::max(0,60-detector.age);
        if (detector.age==0 || detector.age%10 || (owner.scan_t>=0 && s.t-owner.scan_t<10)) continue;
        owner.scan_t=s.t; owner.scan={}; owner.recon_contacts={};
        const Vec site{detector.x,detector.y};
        for (const auto& target:s.units) {
            if (!target.alive || target.seat==owner.seat) continue;
            const auto delta=target.pos()-site;
            if (m1::dot(delta,delta)>6500LL*6500) continue;
            ++owner.scan[delta.x>=0 ? (delta.y<0 ? 0 : 1) : (delta.y>=0 ? 2 : 3)];
            if (target.vis_mask&(1<<owner.seat)) continue;
            const int flags=target.seat | (!target.qb_cd ? 4 : 0) | (!target.cast_cd ? 8 : 0);
            owner.recon_contacts[target.seat]={target.pos(),flags};
            s.events.push_back({14,owner.seat,target.seat,detector.id,target.x,target.y,0,0,0,flags,"RECON_CONTACT"});
        }
    }
}
} // namespace m2
