#pragma once

#include "m1_engine.hpp"
#include "m2_vm.hpp"
#include "m2_ranged.hpp"

namespace m2 {

inline constexpr m1::Config match_config() {
    m1::Config cfg;
    cfg.max_ap=200;
    return cfg;
}

struct Snapshot {
    int t=0, wave=-1;
    std::vector<m1::Unit> units;
    std::vector<m1::Entity> entities;
    std::vector<m1::Event> events;
};

struct UnitStats {
    int max_ap, slide, accel_steps=2, impact_pct=100, force_pct=100;
    int qb_cd, qb_step, qb_cost, guard_cd;
    int qb_pre=1, qb_travel, qb_post=1, qb_bullet_steps, qb_gap_steps;
    int melee_pre, melee_active, melee_post, melee_step, reach, damage, impact, knockback;

    UnitStats(const Loadout& kit,const m1::Config& cfg)
        : max_ap(cfg.max_ap), slide(cfg.boost_speed), qb_cd(cfg.qb_cd), qb_step(cfg.qb_speed),
          qb_cost(cfg.qb_cost), guard_cd(cfg.guard_cd), qb_travel(cfg.qb_travel),
          qb_bullet_steps(cfg.qb_travel), qb_gap_steps(std::max(0,cfg.qb_travel-1)), melee_pre(cfg.blade_pre),
          melee_active(cfg.blade_active), melee_post(cfg.blade_post), melee_step(cfg.blade_speed),
          reach(cfg.blade_reach), damage(cfg.blade_dmg), impact(cfg.blade_imp), knockback(500) {
        if (kit.frame==Frame::LIGHT_FRAME) {
            max_ap=cfg.max_ap*80/100; slide=440; accel_steps=1; impact_pct=115; force_pct=125;
        } else if (kit.frame==Frame::HEAVY_FRAME) {
            max_ap=cfg.max_ap*125/100; slide=330; accel_steps=3; impact_pct=85; force_pct=60;
        }
        if (kit.melee==Melee::PILE_BUNKER) {
            melee_pre=8; melee_active=1; melee_post=10; melee_step=0;
            reach=1300; damage=35; impact=50; knockback=1800;
        } else if (kit.melee==Melee::LASER_WHIP) {
            melee_pre=5; melee_active=1; melee_post=7; melee_step=0;
            reach=2500; damage=16; impact=28; knockback=0;
        }
        if (kit.booster==Booster::QUICK_BOOSTER) {
            qb_cd=16; qb_step=550; qb_cost=8; qb_travel=2; qb_bullet_steps=2; qb_gap_steps=1;
        } else if (kit.booster==Booster::ASSAULT_BOOSTER) {
            qb_cd=18; qb_step=800; qb_cost=16; qb_pre=2; qb_travel=4;
            qb_post=3; qb_bullet_steps=2; qb_gap_steps=3;
        }
        if (has(kit,Os::BUCKLER_EX)) guard_cd+=6;
        if (has(kit,Os::ASSAULT_ARMOR)) max_ap-=10;
        if (has(kit,Os::EMERGENCY_COOL)) slide=slide*95/100;
    }
    int qb_duration() const { return qb_pre+qb_travel+qb_post; }
    m1::Vec slide_toward(m1::Vec current,m1::Vec desired) const {
        const m1::Vec change=desired-current;
        const int cap=(slide+accel_steps-1)/accel_steps;
        const m1::I64 sq=m1::dot(change,change);
        if (sq<=m1::I64(cap)*cap) return desired;
        m1::I64 len=m1::isqrt(sq);
        if (len*len<sq) ++len;
        return current+m1::scale(change,cap,len);
    }
};

class World {
public:
    World(m1::Map map,std::vector<Loadout> kits,std::vector<m1::Vec> spawns,m1::Config cfg=match_config());
    const Snapshot& now() const { return history_[tick_%history_.size()]; }
    const Snapshot& at(int t) const {
        if (t<0 || t>tick_ || tick_-t>=int(history_.size()))
            throw std::out_of_range("M2 snapshot outside observation history");
        return history_[t%history_.size()];
    }
    const Loadout& loadout(int seat) const { return kits_.at(seat); }
    int max_ap(int seat) const { return stats_.at(seat).max_ap; }
    void advance(std::array<m1::Action,4> actions,std::array<bool,4> forfeit={});
    bool done=false;
    int winner=-1;
    std::string reason;
    // Same-snapshot eliminations share places. Survivors at the time limit tie
    // for the remaining places. Each credited enemy kill is one additional point.
    int ffa_score_twice(int seat) const;
    int kills(int seat) const { return kills_.at(seat); }
    int out_at(int seat) const { return eliminated_at_.at(seat); }

private:
    using Vec=m1::Vec;
    using Unit=m1::Unit;
    using Event=m1::Event;
    using I64=m1::I64;
    struct Timers {
        int cast=0, recharge=0, melee=0, qb=0, guard=0, regen=0, slow=0;
        int stagger_end=0, protect_end=0, reveal_through=-1, plan_slot=-1, melee_mask=0;
        int last_force_tick=-1000, last_force_owner=-1;
        int chain_end=0, known_mask=0;
        Vec glide{};
        std::array<Vec,4> last_visible{};
        bool armor_spent=false, cool_spent=false;
        int all_groups=0, groups=0, breaker_used=0, siphon_used=0;
        int core_ready=0, return_end=0, return_id=0, reply_end=0;
        bool buckler_spent=false, siphoned_swing=false;
    };
    struct Intent {
        Vec movement{};
        bool locked=false, pass=false, iframe=false, swing=false, light_fire=false, phased=false;
        bool recall=false, core_action=false;
    };
    enum class HitType { melee, ranged, armor };
    struct Hit {
        Event event;
        int drain=0, refund=0;
        bool emp=false, siphon=false;
    };
    struct Force { int source,target; Vec motion; };
    struct Relocation { int seat; Vec value; bool teleport; int entity_id=-1; };
    struct Step {
        std::array<Intent,4> intent{};
        std::array<const CastPlan*,4> fire{};
        std::array<bool,4> impacted{};
        std::array<bool,4> breach_before_cool{};
        std::array<int,4> killer{-1,-1,-1,-1};
    };
    struct RangeContext {
        World& world;
        Snapshot& s;
        const Snapshot& prev;
        const m1::Map& map;
        const m1::Config& cfg;
        const std::vector<Loadout>& kits;
        int tick;
        Step& step;
        int guard(int seat) const { return world.guard_window(s.units[seat]); }
        bool iframe(int seat) const { return step.intent[seat].iframe; }
        void primary_block(int seat) { world.primary_block(s,seat); }
        int range_pct(int /*seat*/) const { return 100; }
        int structure_damage(int actor,int range_scaled) const {
            return world.equipped_damage(actor,range_scaled,HitType::ranged,false);
        }
        void hit(Event e,int distance=0,int base_impact=0,int jammer=0,bool emp=false) {
            world.queue_hit(s,std::move(e),HitType::ranged,distance,base_impact,jammer,emp);
        }
        void force(int source,int target,Vec displacement) { world.push(source,target,displacement); }
        void teleport(int seat,Vec endpoint,int id) { world.relocations_.push_back({seat,endpoint,true,id}); }
        void recoil(int seat,Vec displacement) { world.relocations_.push_back({seat,displacement,false}); }
        void reveal(int seat) { world.timers_[seat].reveal_through=tick+cfg.fog_reveal_steps; }
    };

    m1::Map map_;
    m1::Config cfg_;
    std::vector<Loadout> kits_;
    std::vector<UnitStats> stats_;
    std::array<Snapshot,10> history_{};
    std::array<Timers,4> timers_{};
    std::array<std::array<CastPlan,6>,4> plans_{};
    std::array<int,4> eliminated_at_{-1,-1,-1,-1}, kills_{};
    std::vector<Hit> hits_;
    std::vector<Force> forces_;
    std::vector<Relocation> relocations_;
    Ranged ranged_;
    int tick_=0;

    // 1-based displacement step; preparation and recovery have no movement or immunity.
    int qb_step_index(const Unit& u) const {
        const auto& st=stats_[u.seat];
        int step=u.ph-st.qb_pre+1;
        return u.mode=="QB" && step>=1 && step<=st.qb_travel ? step : 0;
    }
    bool qb_immunity(const Unit& u) const {
        int step=qb_step_index(u);
        return step && step<=(u.qb_stage==2 ? 1 : stats_[u.seat].qb_bullet_steps);
    }
    int guard_window(const Unit& u) const {
        return u.mode=="GUARD" && u.ph>=1 ? std::max(0,1+guard_active(u.seat)-u.ph) : 0;
    }
    int guard_active(int seat) const { return has(kits_[seat],Os::PARRY_REPLY) ? 2 : cfg_.guard_active; }
    int recharge_steps(int seat) const { return has(kits_[seat],Os::KV_COMPRESS) ? 17 : cfg_.recharge; }
    void primary_block(Snapshot& s,int seat);
    void core_action(Unit& u,const m1::Action& a,Step& step,std::vector<Event>& events);
    void recall_beacons(Snapshot& s,const Step& step);
    void retire_return_beacons(Snapshot& s);
    void scan_beacons(Snapshot& s);
    void core_status(Unit& u,int t) const;
    void fire_group(Unit& u,int requested,Step& step,std::vector<Event>& events);
    static void sort_stage(std::vector<Event>& events,size_t start) {
        std::sort(events.begin()+start,events.end(),[](const Event& a,const Event& b){return a.key()<b.key();});
    }
    void pay(Unit& u,int cost) const { u.attn-=std::min(cost,std::max(0,u.attn-cfg_.active_floor)); }
    void prepare(Snapshot& s);
    void accept(Unit& u,const m1::Action& a,Step& step,std::vector<Event>& events);
    bool blocked(Vec p,int wave) const;
    Vec move(Vec pos,Vec delta,int wave) const;
    void movement(Snapshot& s,Step& step);
    void push(int source,int target,Vec motion);
    bool in_melee(const Unit& actor,Vec point) const;
    void melee(Snapshot& s,Step& step);
    int equipped_damage(int seat,int base,HitType type,bool staggered) const;
    void queue_hit(const Snapshot& s,Event e,HitType type,int distance=0,int base_impact=0,int jammer=0,bool emp=false);
    void resolve_hits(Snapshot& s,Step& step);
    void stagger(Snapshot& s,Step& step);
    void eliminate(Snapshot& s,const Step& step);
    void recover(Snapshot& s,const Step& step);
    void finish(const Snapshot& s,bool forfeits);
};

inline World::World(m1::Map map,std::vector<Loadout> kits,std::vector<Vec> spawns,m1::Config cfg)
    : map_(std::move(map)),cfg_(cfg),kits_(std::move(kits)) {
    if ((kits_.size()!=2 && kits_.size()!=4) || kits_.size()!=spawns.size())
        throw std::invalid_argument("M2 requires two or four loadouts and matching spawn positions");
    if (map_.grid.empty() || map_.grid.front().empty() || map_.waves.size()!=map_.grid.size() ||
        map_.cell<=0 || cfg_.wall_substep<=0)
        throw std::invalid_argument("invalid M2 map or movement configuration");
    for (size_t i=0;i<map_.grid.size();++i) {
        if (map_.grid[i].size()!=map_.grid.front().size() || map_.waves[i].size()!=map_.grid[i].size())
            throw std::invalid_argument("M2 map and collapse rows must match the declared geometry");
    }
    Snapshot& first=history_[0];
    for (auto& s:history_) {
        s.units.resize(kits_.size());
        s.entities.reserve(kits_.size()*cfg_.entity_limit);
        s.events.reserve(kits_.size()*16);
    }
    hits_.reserve(64); forces_.reserve(64); relocations_.reserve(8);
    for (size_t i=0;i<kits_.size();++i) {
        const auto& kit=kits_[i];
        validate(kit);
        auto& tm=timers_[i];
        tm.groups=tm.all_groups=group_start_mask(kit);
        for (int pc=0;pc<kit.cap;++pc)
            if (tm.groups&(1<<pc)) plans_[i][pc]=compile_cast(kit,pc);
        stats_.emplace_back(kit,cfg_);
        Unit& u=first.units[i];
        u.seat=int(i); u.x=spawns[i].x; u.y=spawns[i].y;
        u.ap=stats_[i].max_ap; u.attn=cfg_.max_attn;
        if (tm.groups) while (!(tm.groups&(1<<u.pc))) ++u.pc;
        Vec aim{i==0?1024:-1024,0};
        if (kits_.size()==4) {
            Vec center{map_.cols()*map_.cell/2,map_.rows()*map_.cell/2};
            if (m1::dot(center-u.pos(),center-u.pos())!=0) aim=m1::direction(center-u.pos());
        }
        u.aimx=aim.x; u.aimy=aim.y;
    }
    prepare(first);
}

inline void World::prepare(Snapshot& s) {
    const int all=(1<<s.units.size())-1;
    for (Unit& u:s.units) {
        Timers& tm=timers_[u.seat];
        if (!u.alive) {
            tm={};
            u.vx=0; u.vy=0; u.mode="FREE"; u.ph=0;
        }
        auto remaining=[&](int t){return std::max(0,t-s.t);};
        core_status(u,s.t);
        u.cast_cd=remaining(tm.cast); u.rech_cd=remaining(tm.recharge);
        u.melee_cd=remaining(tm.melee); u.qb_cd=remaining(tm.qb); u.guard_cd=remaining(tm.guard);
        u.slow_t=remaining(tm.slow); u.guard_t=guard_window(u); u.qb_iframe=qb_immunity(u);
        if (u.mode!="QB") u.qb_stage=0;
        u.qb_chain_t=(u.mode=="FREE" || u.mode=="GUARD") ? remaining(tm.chain_end) : 0;
        u.stagger_t=u.mode=="STAGGER" ? remaining(tm.stagger_end) : 0;
        int delay=8-2*std::min(4,u.attn/20);
        u.seen_t=std::max(u.seen_t,s.t-delay);
        u.vis_mask=0;
        if (!u.alive) continue;
        if (map_.tile_at(u.pos(),s.wave)!='"' || s.t<=tm.reveal_through) {
            u.vis_mask=all;
            continue;
        }
        for (const Unit& observer:s.units) {
            Vec delta=observer.pos()-u.pos();
            if (observer.alive && m1::dot(delta,delta)<=I64(cfg_.fog_range)*cfg_.fog_range)
                u.vis_mask|=1<<observer.seat;
        }
    }
    // Decisions use only the last position actually delivered to this observer.
    // Do this after computing every visibility mask, including on snapshot zero.
    scan_beacons(s);
    for (Unit& observer:s.units) {
        auto& tm=timers_[observer.seat];
        for (const Unit& target:s.units) {
            const int j=target.seat, bit=1<<j;
            int& seen=observer.unit_seen_t[j];
            if (j==observer.seat) { seen=s.t; continue; }
            int delay=8-2*std::min(4,observer.attn/20);
            if (tm.known_mask&bit) {
                const Vec delta=tm.last_visible[j]-observer.pos();
                const I64 dist=m1::dot(delta,delta);
                const Chip chip=kits_[observer.seat].chip;
                if ((chip==Chip::CQC_CHIP && dist<=5000LL*5000) ||
                    (chip==Chip::NEURAL_CHIP && dist>=8000LL*8000)) delay=std::max(0,delay-4);
                else if (chip==Chip::CQC_CHIP && dist>=8000LL*8000) delay=std::min(8,delay+2);
            }
            seen=std::max(seen,s.t-delay);
            const Unit& sample=(seen==s.t ? s : at(seen)).units[j];
            if (sample.alive && (sample.vis_mask&(1<<observer.seat))) {
                tm.known_mask|=bit;
                tm.last_visible[j]=sample.pos();
            }
        }
    }
}

inline void World::accept(Unit& u,const m1::Action& a,Step& step,std::vector<Event>& events) {
    const int seat=u.seat;
    Timers& tm=timers_[seat];
    Intent& in=step.intent[seat];
    const UnitStats& st=stats_[seat];
    const bool chain=u.qb_chain_t>0;
    const bool qb_ready=(tick_>=tm.qb || chain) && u.attn>=cfg_.active_floor+st.qb_cost;
    const bool cancel=u.mode=="GUARD" && a.act==3 && qb_ready;
    if (a.act==5 && u.mode!="FREE") core_action(u,a,step,events);
    if (u.mode=="FREE" || cancel) {
        if (a.ax || a.ay) {
            Vec aim=m1::direction({a.ax,a.ay});
            u.aimx=aim.x; u.aimy=aim.y;
        }
        if (a.act==5) core_action(u,a,step,events);
        if ((a.act==1 || (a.act>=10 && a.act<=15 && has(kits_[seat],Os::FIRE_CONTROL))) &&
            tick_>=tm.cast && tick_>=tm.recharge) {
            fire_group(u,a.act==1 ? u.pc : a.act-10,step,events);
        } else if (a.act==2 && tick_>=tm.melee && u.attn>=cfg_.active_floor+cfg_.blade_cost) {
            u.attn-=cfg_.blade_cost; tm.melee=tick_+cfg_.blade_cd; tm.melee_mask=0;
            tm.siphoned_swing=false;
            u.mode="MELEE"; u.ph=0;
        } else if (a.act==3 && qb_ready) {
            u.attn-=st.qb_cost;
            if (!chain) tm.qb=tick_+st.qb_cd;
            tm.chain_end=!chain && kits_[seat].booster==Booster::QUICK_BOOSTER ?
                tick_+st.qb_duration()+6 : 0;
            u.mode="QB"; u.ph=0; u.qb_stage=chain ? 2 : 1;
            events.push_back({2,seat,-1,-1,u.x,u.y,0,0,u.qb_stage,0,"QB"});
        } else if (a.act==4 && tick_>=tm.guard) {
            pay(u,cfg_.guard_cost); tm.guard=tick_+st.guard_cd;
            tm.buckler_spent=false;
            u.mode="GUARD"; u.ph=0;
        }
    }
    if (u.mode=="CAST_LOCK" && u.ph==plans_[seat][tm.plan_slot].windup)
        step.fire[seat]=&plans_[seat][tm.plan_slot];
    in.locked=in.core_action || u.mode!="FREE";
    const int displacement=qb_step_index(u);
    in.iframe=qb_immunity(u); in.pass=displacement && displacement<=st.qb_gap_steps;
    in.swing=u.mode=="MELEE" && u.ph>=st.melee_pre && u.ph<st.melee_pre+st.melee_active;
    int speed=0;
    Vec dir=u.aim();
    if (displacement) speed=st.qb_step;
    else if (in.swing) speed=st.melee_step;
    else if (u.mode=="FREE" || u.mode=="GUARD") {
        speed=u.mode=="GUARD" ? st.slide/2 : st.slide;
        dir=m1::direction({a.mx,a.my});
    }
    if (tick_<tm.slow) speed=speed*60/100;
    const Vec desired=m1::scale(dir,speed,1024);
    if (!in.core_action && (u.mode=="FREE" || u.mode=="GUARD")) {
        tm.glide=st.slide_toward(tm.glide,desired);
        in.movement=tm.glide;
    } else {
        tm.glide={};
        in.movement=in.core_action ? Vec{} : desired;
    }
}

} // namespace m2

#include "m2_os.hpp"
#include "m2_unit_stages.hpp"
