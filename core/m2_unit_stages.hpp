#pragma once
// The stage definitions are included by m2_engine.hpp after World and Ranged.
namespace m2 {

inline bool World::blocked(Vec p,int wave) const {
    const int cell=map_.cell, r=cfg_.body_r;
    const int left=std::max(0,m1::geometry::floor_div(p.x-r,cell));
    const int right=std::min(map_.cols()-1,m1::geometry::floor_div(p.x+r,cell));
    const int top=std::max(0,m1::geometry::floor_div(p.y-r,cell));
    const int bottom=std::min(map_.rows()-1,m1::geometry::floor_div(p.y+r,cell));
    for (int row=top;row<=bottom;++row) {
        for (int col=left;col<=right;++col) {
            if (map_.tile(col,row,wave)!='#') continue;
            const int x=col*cell,y=row*cell;
            if (m1::geometry::box_distance_sq(p,x,y,x+cell,y+cell)<I64(r)*r) return true;
        }
    }
    return ranged_.blocks_body(p,r);
}

inline World::Vec World::move(Vec pos,Vec delta,int wave) const {
    if (!delta.x && !delta.y) return pos;
    I64 sq=m1::dot(delta,delta), len=m1::isqrt(sq);
    if (len*len<sq) ++len;
    int count=int((len+cfg_.wall_substep-1)/cfg_.wall_substep);
    Vec scheduled{};
    for (int i=1;i<=count;++i) {
        Vec next=m1::scale(delta,i,count), sub=next-scheduled;
        scheduled=next;
        if (!blocked(pos+sub,wave)) { pos=pos+sub; continue; }
        for (int axis=0;axis<2;++axis) {
            int amount=axis==0 ? sub.x : sub.y;
            auto offset=[&](int d) {
                if (amount<0) d=-d;
                return axis==0 ? Vec{d,0} : Vec{0,d};
            };
            int lo=0, hi=std::abs(amount);
            while (lo<hi) {
                int mid=lo+(hi-lo+1)/2;
                if (blocked(pos+offset(mid),wave)) hi=mid-1; else lo=mid;
            }
            pos=pos+offset(lo);
        }
    }
    return pos;
}

inline void World::push(int source,int target,Vec motion) {
    motion=m1::scale(motion,stats_[target].force_pct,100);
    if (motion.x || motion.y) forces_.push_back({source,target,motion});
}

inline void World::movement(Snapshot& s,Step& step) {
    for (Unit& u:s.units) {
        if (!u.alive) continue;
        Vec next=move(u.pos(),step.intent[u.seat].movement,s.wave);
        if (!step.intent[u.seat].core_action && (u.mode=="FREE" || u.mode=="GUARD"))
            timers_[u.seat].glide=next-u.pos();
        u.x=next.x; u.y=next.y;
    }
    // Resolve simultaneous impulses as a vector sum. Only an enemy force
    // contributing to the achieved displacement can earn abyss kill credit.
    std::array<Vec,4> impulses{},displacements{};
    for (const Force& f:forces_) impulses[f.target]=impulses[f.target]+f.motion;
    for (Unit& u:s.units) {
        Vec delta=impulses[u.seat];
        if (!u.alive || (!delta.x && !delta.y)) continue;
        Vec next=move(u.pos(),delta,s.wave);
        displacements[u.seat]=next-u.pos();
        u.x=next.x; u.y=next.y;
    }
    for (const Force& f:forces_) {
        if (f.source!=f.target && m1::dot(displacements[f.target],f.motion)>0) {
            auto& tm=timers_[f.target];
            tm.last_force_owner=f.source; tm.last_force_tick=tick_;
        }
    }
    forces_.clear();
    std::array<Vec,4> separation{};
    const int diameter=2*cfg_.body_r;
    for (size_t i=0;i<s.units.size();++i) {
        if (!s.units[i].alive || step.intent[i].pass) continue;
        for (size_t j=i+1;j<s.units.size();++j) {
            if (!s.units[j].alive || step.intent[j].pass) continue;
            Vec delta=s.units[j].pos()-s.units[i].pos();
            I64 sq=m1::dot(delta,delta);
            if (sq>=I64(diameter)*diameter) continue;
            int overlap=diameter-int(m1::isqrt(sq));
            Vec dir=sq ? m1::direction(delta) : Vec{1024,0};
            separation[i]=separation[i]-m1::scale(dir,overlap/2,1024);
            separation[j]=separation[j]+m1::scale(dir,overlap-overlap/2,1024);
        }
    }
    for (Unit& u:s.units) {
        if (!u.alive) continue;
        Vec next=move(u.pos(),separation[u.seat],s.wave);
        u.x=next.x; u.y=next.y;
        Vec change=next-now().units[u.seat].pos();
        u.vx=change.x; u.vy=change.y;
    }
}

inline bool World::in_melee(const Unit& actor,Vec point) const {
    Vec delta=point-actor.pos();
    const Melee weapon=kits_[actor.seat].melee;
    const int reach=stats_[actor.seat].reach;
    const I64 dist=m1::dot(delta,delta);
    if (weapon==Melee::PILE_BUNKER) {
        // A 600 mm wide column. Its front face, not a circular arc, sets reach.
        constexpr int half_width=300;
        if (dist>I64(reach)*reach+half_width*half_width) return false;
        I64 along=m1::dot(actor.aim(),delta);
        I64 side=I64(actor.aimx)*delta.y-I64(actor.aimy)*delta.x;
        I64 scale=m1::dot(actor.aim(),actor.aim());
        return along>=0 && along*along<=I64(reach)*reach*scale &&
            side*side<=I64(half_width)*half_width*scale;
    }
    if (dist>I64(reach)*reach) return false;
    if (weapon==Melee::PULSE_BLADE) return m1::in_front(actor.aim(),delta);
    I64 along=m1::dot(actor.aim(),delta);
    I64 side=I64(actor.aimx)*delta.y-I64(actor.aimy)*delta.x;
    return along>=0 && std::abs(side)*1000000<=along*3732051; // tan(75°)
}

inline int World::equipped_damage(int seat,int base,HitType type,bool staggered) const {
    if (type==HitType::armor) return base;
    const Loadout& kit=kits_[seat];
    I64 damage=base, divisor=1;
    if (type==HitType::melee && staggered) {
        damage*=cfg_.direct_num;
        divisor*=cfg_.direct_den;
        if (has(kit,Os::DIRECT_BOOST)) {
            // Add 0.15 to the configured direct-hit multiplier before rounding.
            damage=damage*20+I64(base)*divisor*3;
            divisor*=20;
        }
    } else if (!staggered && has(kit,Os::DIRECT_BOOST)) {
        damage*=90; divisor*=100;
    }
    if (type==HitType::ranged && kit.chip==Chip::NEURAL_CHIP) { damage*=90; divisor*=100; }
    const int effective=int(damage/divisor);
    if (!has(kit,Os::OVERCHARGE_CORE)) return effective;
    const int boosted=int(damage*110/(divisor*100));
    return effective>=6 ? std::max(boosted,effective+1) : boosted;
}

inline void World::queue_hit(const Snapshot& s,Event e,HitType type,int /*distance*/,int base_impact,int jammer,bool emp) {
    if (!s.units[e.target].alive) return;
    const Loadout& actor=kits_[e.actor];
    const Loadout& target=kits_[e.target];
    const Unit& victim=s.units[e.target];
    if (e.code==4) {
        e.dmg=1; e.imp=0;
        hits_.push_back({std::move(e)});
        return;
    }
    I64 imp=e.imp, imp_den=1;
    const bool reply=e.source_id=="REPLY_PULSE";
    if (type!=HitType::armor && !reply && e.actor!=e.target) {
        const auto delta=s.units[e.actor].pos()-victim.pos();
        if (type==HitType::ranged && actor.chip==Chip::CQC_CHIP && m1::dot(delta,delta)<=5000LL*5000) {
            imp*=110; imp_den*=100;
        }
        if (has(actor,Os::BLIND_OVERDRIVE)) {
            const auto& shooter=now().units[e.actor];
            const int seen=shooter.unit_seen_t[e.target];
            const int delay=tick_-(seen<0 ? shooter.seen_t : seen);
            imp*=delay>=4 ? 115 : delay==0 ? 90 : 100;
            imp_den*=100;
        }
    }
    imp*=stats_[e.target].impact_pct; imp_den*=100;
    if (has(target,Os::OVERCHARGE_CORE)) { imp*=120; imp_den*=100; }
    const bool blocked=e.code==5;
    auto& guard=timers_[e.target];
    const bool perfect=blocked && e.actor!=e.target && has(target,Os::BUCKLER_EX) && victim.ph>=1 && victim.ph<=2 &&
                       base_impact>=20 && !guard.buckler_spent;
    if (blocked) imp_den*=5;
    if (perfect) { imp_den*=2; guard.buckler_spent=true; }
    e.dmg=blocked ? 0 : reply ? e.dmg : equipped_damage(e.actor,e.dmg,type,victim.mode=="STAGGER");
    e.imp=int(imp/imp_den);
    hits_.push_back({std::move(e),blocked?0:jammer,perfect?6:0,!blocked && emp,
                     type==HitType::melee && has(actor,Os::VAMP_SIPHON)});
}

inline void World::resolve_hits(Snapshot& s,Step& step) {
    if (hits_.empty()) return;
    std::sort(hits_.begin(),hits_.end(),[](const Hit& a,const Hit& b){return a.event.key()<b.event.key();});
    std::array<int,4> healing{}, refund{}, drain{}, taken{}, waiting{};
    std::array<bool,4> emp{};
    for (const Hit& hit:hits_) {
        const Event& e=hit.event;
        const int target=e.target;
        auto& attacker=timers_[e.actor];
        if (hit.siphon && !attacker.siphoned_swing && attacker.siphon_used<4) {
            attacker.siphoned_swing=true; ++attacker.siphon_used;
            healing[e.actor]+=4; refund[e.actor]+=8;
            s.events.push_back({14,e.actor,target,e.entity_id,e.x,e.y,0,0,4-attacker.siphon_used,0,"VAMP_SIPHON"});
        }
        refund[target]+=hit.refund;
        if (hit.refund) s.events.push_back({14,target,e.actor,e.entity_id,e.x,e.y,0,0,hit.refund,0,"BUCKLER_EX"});
        drain[target]+=e.imp+hit.drain;
        if (e.imp>0 || hit.drain>0) {
            step.impacted[target]=true;
            int stall=hit.drain>0 ? 24 : kits_[target].chip==Chip::NEURAL_CHIP ? 8 : cfg_.hit_regen_wait;
            waiting[target]=std::max(waiting[target],stall);
        }
        emp[target]=emp[target] || hit.emp;
    }
    // A simultaneous siphon offsets damage in the same stage, including a
    // mutual melee exchange. Only an actually lethal damaging event earns a KO.
    for (Hit& hit:hits_) {
        const Event& e=hit.event;
        const int target=e.target;
        const int threshold=s.units[target].ap+healing[target];
        if (taken[target]<threshold && taken[target]+e.dmg>=threshold) step.killer[target]=e.actor;
        taken[target]+=e.dmg;
        s.events.push_back(std::move(hit.event));
    }
    for (Unit& u:s.units) {
        if (!u.alive) continue;
        int i=u.seat;
        auto& tm=timers_[i];
        int old_ap=u.ap;
        const int max_ap=stats_[i].max_ap;
        u.ap=std::clamp(u.ap+healing[i]-taken[i],0,max_ap);
        int floor=tick_<tm.protect_end ? 1 : 0;
        u.attn=std::clamp(u.attn+refund[i]-drain[i],floor,cfg_.max_attn);
        if (waiting[i]>0) tm.regen=std::max(tm.regen,tick_+waiting[i]);
        if (emp[i]) tm.slow=tick_+1+30;
        if (I64(old_ap)*4>=max_ap && u.ap>0 && I64(u.ap)*4<max_ap &&
            !tm.cool_spent && has(kits_[i],Os::EMERGENCY_COOL)) {
            step.breach_before_cool[i]=u.attn==0 && step.impacted[i];
            tm.cool_spent=true; u.attn=std::min(cfg_.max_attn,u.attn+20);
            s.events.push_back({14,i,-1,-1,u.x,u.y,0,0,20,0,"EMERGENCY_COOL"});
        }
    }
    hits_.clear();
}

inline void World::melee(Snapshot& s,Step& step) {
    const size_t start=s.events.size();
    int broken=0;
    for (const Unit& a:s.units) {
        if (!a.alive || !step.intent[a.seat].swing) continue;
        const auto& st=stats_[a.seat];
        auto& hit_mask=timers_[a.seat].melee_mask;
        Melee weapon=kits_[a.seat].melee;
        if (weapon==Melee::LASER_WHIP) {
            ranged_.clear_projectiles([&](const m1::Entity& p){
                return p.owner!=a.seat && in_melee(a,{p.x,p.y});
            });
        }
        for (const Unit& b:s.units) {
            int bit=1<<b.seat;
            if (!b.alive || a.seat==b.seat || (hit_mask&bit) || !in_melee(a,b.pos())) continue;
            hit_mask|=bit;
            const bool direct=b.mode=="STAGGER";
            bool shield=guard_window(b)>0 && m1::in_front(b.aim(),a.pos()-b.pos());
            std::string source(name(weapon));
            queue_hit(s,{direct?8:3,a.seat,b.seat,-1,b.x,b.y,st.damage,st.impact*(shield?2:1),
                         -1,0,source},HitType::melee);
            if (shield) {
                broken|=bit;
                s.events.push_back({6,a.seat,b.seat,-1,b.x,b.y,0,0,-1,0,source});
            }
            if (st.knockback) push(a.seat,b.seat,m1::scale(m1::direction(b.pos()-a.pos()),st.knockback,1024));
        }
    }
    resolve_hits(s,step);
    for (Unit& u:s.units) {
        if (broken&(1<<u.seat)) { u.mode="FREE"; u.ph=0; u.guard_t=0; }
    }
    sort_stage(s.events,start);
}

inline void World::stagger(Snapshot& s,Step& step) {
    const size_t start=s.events.size();
    auto breached=[&](const Unit& u){
        return u.alive && u.ap>0 && (u.attn==0 || step.breach_before_cool[u.seat]) &&
               u.mode!="STAGGER" && step.impacted[u.seat];
    };
    do {
        for (Unit& u:s.units) {
            if (!breached(u)) continue;
            u.mode="STAGGER"; u.ph=0;
            auto& tm=timers_[u.seat];
            tm.stagger_end=tick_+1+cfg_.stagger; tm.plan_slot=-1;
            s.events.push_back({7,-1,u.seat,-1,u.x,u.y,0,0,cfg_.stagger,0,"NONE"});
            if (!has(kits_[u.seat],Os::ASSAULT_ARMOR) || tm.armor_spent) continue;
            tm.armor_spent=true;
            constexpr int counter_impact=15, counter_reach=1800;
            s.events.push_back({14,u.seat,-1,-1,u.x,u.y,0,0,counter_impact,0,"ASSAULT_ARMOR"});
            for (const Unit& b:s.units) {
                if (!b.alive || b.ap<=0 || u.seat==b.seat) continue;
                const auto delta=b.pos()-u.pos();
                if (m1::dot(delta,delta)<=I64(counter_reach)*counter_reach)
                    queue_hit(s,{3,u.seat,b.seat,-1,b.x,b.y,0,counter_impact,-1,0,"ASSAULT_ARMOR"},HitType::armor);
            }
        }
        if (hits_.empty()) break;
        resolve_hits(s,step);
    } while (true);
    sort_stage(s.events,start);
}

inline void World::eliminate(Snapshot& s,const Step& step) {
    const size_t start=s.events.size();
    int wave=s.wave+1;
    if (wave<6 && tick_==cfg_.shrink_start+wave*cfg_.shrink_every) {
        s.wave=wave;
        s.events.push_back({12,-1,-1,-1,0,0,0,0,wave,0,"NONE"});
    }
    for (Unit& u:s.units) {
        if (!u.alive) continue;
        const int i=u.seat;
        const bool depleted=u.ap<=0;
        if (!depleted && (step.intent[i].pass || step.intent[i].phased || map_.tile_at(u.pos(),s.wave)!='~'))
            continue;
        Timers& tm=timers_[i];
        int killer=depleted ? step.killer[i] : tick_-tm.last_force_tick<30 ? tm.last_force_owner : -1;
        s.events.push_back({depleted?11:10,killer,i,-1,u.x,u.y,0,0,-1,0,"NONE"});
        if (killer>=0 && killer!=i) ++kills_[killer];
        u.alive=0; eliminated_at_[i]=s.t;
    }
    sort_stage(s.events,start);
}

inline void World::recover(Snapshot& s,const Step& step) {
    for (Unit& u:s.units) {
        if (!u.alive) continue;
        const int i=u.seat;
        auto& tm=timers_[i];
        const auto& st=stats_[i];
        if (u.mode=="STAGGER") {
            if (s.t==tm.stagger_end) {
                u.attn=cfg_.max_attn; u.mode="FREE"; u.ph=0;
                tm.protect_end=s.t+cfg_.protection;
            } else if (now().units[i].mode=="STAGGER") {
                ++u.ph;
            }
            continue;
        }
        bool siphon_fire=step.intent[i].light_fire && has(kits_[i],Os::VAMP_SIPHON);
        if (!step.intent[i].locked && tick_>=tm.regen && !siphon_fire) {
            int regen=cfg_.regen*(map_.tile_at(u.pos(),s.wave)=='*' ? 2 : 1);
            u.attn=std::min(cfg_.max_attn,u.attn+regen);
        }
        if (u.mode=="FREE") continue;
        ++u.ph;
        if ((u.mode=="MELEE" && u.ph>=st.melee_pre+st.melee_active+st.melee_post) ||
            (u.mode=="QB" && u.ph>=st.qb_duration()) ||
            (u.mode=="GUARD" && u.ph>=1+guard_active(i)+cfg_.guard_post) ||
            (u.mode=="CANCEL_RECOVERY" && u.ph>=2) ||
            (u.mode=="CAST_LOCK" && u.ph>=plans_[i][tm.plan_slot].windup+4)) {
            u.mode="FREE"; u.ph=0; tm.plan_slot=-1;
        }
    }
}

inline int World::ffa_score_twice(int seat) const {
    int mine=eliminated_at_.at(seat);
    int earlier=0, tied=0;
    for (size_t i=0;i<kits_.size();++i) {
        int other=eliminated_at_[i];
        if (other==mine) ++tied;
        if (other>=0 && (mine<0 || other<mine)) ++earlier;
    }
    return 2*earlier+tied-1+2*kills_[seat];
}

inline void World::finish(const Snapshot& s,bool forfeits) {
    int alive=0, survivor=-1;
    for (const Unit& u:s.units) {
        if (u.alive) { ++alive; survivor=u.seat; }
    }
    if (alive<2) {
        done=true; winner=alive==0 ? -1 : survivor;
        bool hp=false, abyss=false;
        for (const Event& e:s.events) { hp|=e.code==11; abyss|=e.code==10; }
        if (forfeits && !hp && !abyss) reason="FORFEIT";
        else if (alive==0) reason="DOUBLE_KO";
        else reason=hp ? "HP_KO" : "ABYSS";
    } else if (s.t>=cfg_.max_steps) {
        done=true; reason="TIME"; winner=-1;
        if (s.units.size()==2 && s.units[0].ap!=s.units[1].ap)
            winner=s.units[0].ap>s.units[1].ap ? 0 : 1;
    }
}

inline void World::advance(std::array<m1::Action,4> actions,std::array<bool,4> forfeits) {
    if (done) return;
    const Snapshot& prev=now();
    Snapshot& s=history_[(tick_+1)%history_.size()];
    s.t=tick_+1; s.wave=prev.wave; s.units=prev.units; s.events.clear();
    Step step;
    bool forfeited=false;
    int remaining=0;
    for (Unit& u:s.units) {
        if (!u.alive) continue;
        if (forfeits[u.seat]) {
            u.alive=0; eliminated_at_[u.seat]=s.t; forfeited=true;
        } else ++remaining;
    }
    if (remaining<=1) {
        s.entities=prev.entities;
        for (Unit& u:s.units) { u.vx=0; u.vy=0; }
    } else {
        for (Unit& u:s.units) if (u.alive) accept(u,actions[u.seat],step,s.events);
        movement(s,step);
        melee(s,step);
        const size_t start=s.events.size();
        RangeContext context{*this,s,prev,map_,cfg_,kits_,tick_,step};
        ranged_.step(context,step.fire);
        resolve_hits(s,step);
        for (const Relocation& relocation:relocations_) {
            Unit& u=s.units[relocation.seat];
            if (!u.alive) continue;
            Vec p=relocation.value;
            if (relocation.teleport) {
                if (p.x<0 || p.y<0 || p.x>=map_.cols()*map_.cell || p.y>=map_.rows()*map_.cell ||
                    blocked(p,s.wave)) continue;
                step.intent[u.seat].phased=true;
                s.events.push_back({13,u.seat,-1,relocation.entity_id,p.x,p.y,0,0,-1,0,"PHASE_ANCHOR"});
            } else {
                p=move(u.pos(),p,s.wave);
            }
            u.x=p.x; u.y=p.y;
            Vec delta=p-prev.units[u.seat].pos();
            u.vx=delta.x; u.vy=delta.y;
        }
        relocations_.clear();
        sort_stage(s.events,start);
        stagger(s,step);
        recall_beacons(s,step);
        eliminate(s,step);
        recover(s,step);
    }
    retire_return_beacons(s);
    finish(s,forfeited);
    prepare(s);
    ++tick_;
}

} // namespace m2
