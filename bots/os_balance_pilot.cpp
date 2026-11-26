// Shared driver for the core OS/passive firmware comparisons. Equipment is
// the only experimental variable. Every variant predicts incoming rounds.
#include "sparring_navigation.hpp"

namespace {
using sparring::distance_mm;
using m1::Vec;
using M=m2::Module;
using O=m2::Os;

struct Pilot {
    sparring::Navigator nav;
    m1::Map map;
    m2::Loadout kit;
    m2::UnitStats stats{kit,sparring::rules};
    std::array<m2::CastPlan,6> plans{};
    int group_mask=0;
    bool beam_control=false;

    void equip(const bot::Match& match) {
        map.cell=match.cell;
        map.grid=match.terrain;
        map.waves=match.waves;
        kit=sparring::read_kit(match.loadouts[match.seat]);
        stats=m2::UnitStats(kit,sparring::rules);
        group_mask=m2::group_start_mask(kit);
        beam_control=std::count(kit.slots.begin(),kit.slots.end(),M::RAIL_BEAM)>=2;
        for (int slot=0;slot<kit.cap;++slot) {
            if (group_mask&(1<<slot)) plans[slot]=m2::compile_cast(kit,slot);
        }
    }

    bool firing_lane(int wave,Vec origin,Vec target) const {
        m2::ballistics::Contact hit;
        m2::ballistics::terrain_contact(map,wave,origin,target-origin,0,hit);
        return !hit.time.valid();
    }

    Vec shield_aim(const bot::Match& match,Vec here) const {
        const int active=m2::has(kit,O::PARRY_REPLY) ? 2 : sparring::rules.guard_active;
        const int lag=match.t-match.seen;
        int nearest=active+1;
        Vec aim{};
        for (const auto& shot:match.entities) {
            if (shot.owner==match.seat || (shot.kind!="PULSE_RIFLE" && shot.kind!="MISSILE" &&
                shot.kind!="SHOTGUN_PELLET" && shot.kind!="REPLY_PULSE" && shot.kind!="BAZOOKA")) continue;
            const Vec speed{shot.vx,shot.vy};
            const Vec origin{shot.x,shot.y};
            const Vec offset=origin+m1::scale(speed,lag,1)-here;
            const int radius=sparring::rules.guard_r+shot.r;
            if (m1::dot(offset,offset)<=m1::I64(radius)*radius || m1::dot(speed,offset)>=0) continue;
            // The shield is inactive on the deployment step. Aim at the
            // predicted point on its circumference after raising the guard.
            const auto entry=m1::geometry::circle(offset,m1::scale(speed,active+1,1),radius,true);
            if (!entry.valid() || (active+1)*entry.n<entry.d) continue;
            const int eta=int((active+1)*entry.n/entry.d);
            if (eta>=nearest || !firing_lane(match.wave,origin,here)) continue;
            nearest=eta;
            aim=offset+m1::scale(speed,(active+1)*entry.n,entry.d);
        }
        return aim;
    }

    int opportunity(int slot,int distance,int enemy_guard,bool open) const {
        if (!open) return 0;
        switch (plans[slot].shots[0].module) {
        case M::SHOTGUN_PELLET: return distance<=3300 && !enemy_guard ? 4 : 0;
        case M::PULSE_RIFLE: return distance<=7900 && !enemy_guard ? 2 : 0;
        case M::MISSILE:
            if (distance<1600 || distance>9800) return 0;
            return plans[slot].shots[0].trigger==M::TRIG_TRAIL && distance<=6300 ? 4 : 2;
        case M::RAIL_BEAM: return distance<=12500 ? 3 : 0;
        default: return 0;
        }
    }

    Vec lead(const bot::Unit& enemy,Vec delta,int time,int speed,int windup) const {
        const int distance=distance_mm(delta.x,delta.y);
        const int travel=speed>0 ? std::max(0,distance-900)/speed : 0;
        const int future=std::min(12,time-enemy.seen_t+travel+windup);
        return delta+m1::scale({enemy.vx,enemy.vy},future,1);
    }

    bot::Action decide(const bot::Match& match,const bot::Unit& me) {
        const Vec here{me.x,me.y};
        const Vec center{match.cols*match.cell/2,match.rows*match.cell/2};
        const auto* enemy=bot::nearest_visible(match);
        if (!enemy) {
            const Vec route=nav.approach(match,center.x,center.y);
            return {route.x,route.y,0,0,0};
        }
        const Vec target{enemy->x,enemy->y};
        const Vec delta=target-here;
        const int distance=distance_mm(delta.x,delta.y);
        const bool open=firing_lane(match.wave,here,target);
        const int enemy_stagger=enemy->stagger_t-(match.t-enemy->seen_t);
        const int enemy_guard=std::max(0,enemy->guard_t-(match.t-enemy->seen_t));
        const bool punish=enemy_stagger>stats.melee_pre;
        const bool dispatch=m2::has(kit,O::FIRE_CONTROL);
        const auto current=plans[me.pc].shots[0].module;
        int wanted=5200;
        if (beam_control) wanted=current==M::RAIL_BEAM ? 9000 : 6900;
        if (current==M::SHOTGUN_PELLET && !dispatch) wanted=2700;
        if (punish) wanted=1000;
        const auto toward=m1::direction(delta);
        const int radial=std::clamp(distance-wanted,-2400,2400);
        const int tangent=distance>wanted+1800 || punish ? 0 : 1300;
        Vec route{(toward.x*radial-toward.y*tangent)/1024,(toward.y*radial+toward.x*tangent)/1024};
        if (!open || punish || distance>wanted+1800) route=nav.approach(match,target.x,target.y);

        if (!me.guard_cd && me.attn>=sparring::rules.active_floor+5) {
            const Vec aim=shield_aim(match,here);
            if (aim.x || aim.y) return {0,0,4,aim.x,aim.y};
        }
        if (me.reply_t>0 && open && !enemy_guard && distance<=8200) {
            const Vec aim=lead(*enemy,delta,match.t,1050,0);
            return {route.x,route.y,5,aim.x,aim.y};
        }
        if (open && !me.melee_cd && distance<=stats.reach+600 &&
            (punish || (enemy_guard && distance<=1500)))
            return {0,0,2,delta.x,delta.y};
        if (open && punish && !me.qb_cd && distance>stats.reach+700 && distance<=4100)
            return {route.x,route.y,3,delta.x,delta.y};

        if (me.cast_cd || me.rech_cd) return {route.x,route.y,0,delta.x,delta.y};
        int slot=me.pc;
        int value=opportunity(slot,distance,enemy_guard,open);
        const bool affordable=me.attn>=sparring::rules.active_floor+plans[slot].cost;
        if (dispatch) {
            bool usable=value>0;
            if (!affordable) value=0;
            for (int i=0;i<kit.cap;++i) {
                if (i==me.pc || !(me.group_mask&(1<<i))) continue;
                const int score=opportunity(i,distance,enemy_guard,open);
                usable=usable || score>0;
                if (me.attn<sparring::rules.active_floor+plans[i].cost+4) continue;
                if (score>value) {
                    value=score;
                    slot=i;
                }
            }
            if (!usable && open && distance<=9800 && me.group_mask!=group_mask)
                return {route.x,route.y,5,delta.x,delta.y};
        }
        if (!value) return {route.x,route.y,0,delta.x,delta.y};
        const auto& plan=plans[slot];
        const auto& payload=m2::payload_stats(plan.shots[0].module);
        const Vec aim=lead(*enemy,delta,match.t,payload.speed,plan.windup);
        return {route.x,route.y,slot==me.pc ? 1 : 10+slot,aim.x,aim.y};
    }

    bot::Action operator()(const bot::Match& match) {
        if (match.t==0) equip(match);
        const auto& me=match.units[match.seat];
        return nav.protect(match,me.mode=="FREE" ? decide(match,me) : bot::Action{});
    }
};
}

int main() { return bot::run(Pilot{}); }
