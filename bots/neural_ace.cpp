// Strong sparring pilot. Its tactical decisions use the observations at its seat.
#include "sparring_navigation.hpp"

namespace {
using sparring::Dir;
using sparring::safe_footing;
using m1::Vec;
using M=m2::Module;
namespace flight=m2::ballistics;
constexpr auto rules=m2::match_config();
constexpr int well_horizon=rules.stagger+8;

struct WellPath {
    std::array<Vec,well_horizon> positions{};
    int ready=0, end=0, radius=0, pull=0;
};
using Wells=std::vector<WellPath>;

bool sightline(const m1::Map& map, int wave, Vec from, Vec to, int radius=0) {
    flight::Contact hit;
    flight::terrain_contact(map,wave,from,to-from,radius,hit);
    return !hit.time.valid();
}

// Reflect the target about a tile face, then check that both legs fit.
Vec bank_direction(const m1::Map& map, int wave, Vec from, Vec target, int radius) {
    int shortest=15000;
    Vec best{};
    for (int y=0; y<map.rows(); ++y) for (int x=0; x<map.cols(); ++x) {
        if (map.tile(x,y,wave)!='#') continue;
        for (int face=0; face<4; ++face) {
            const bool vertical=face<2;
            const int inset=radius+4;
            const int wall=(vertical?x:y)*map.cell+((face&1)?map.cell+inset:-inset);
            const int start=vertical?from.x:from.y, end=vertical?target.x:target.y;
            if ((face&1) ? (start<=wall || end<=wall) : (start>=wall || end>=wall)) continue;
            const int across=2*wall-start-end;
            int tangent=vertical?from.y:from.x;
            tangent+=int(m1::I64(vertical?target.y-from.y:target.x-from.x)*(wall-start)/across);
            const int lower=(vertical?y:x)*map.cell;
            if (tangent<lower || tangent>lower+map.cell) continue;
            const Vec point=vertical?Vec{wall,tangent}:Vec{tangent,wall};
            const Vec first=point-from, second=target-point;
            const int length=flight::length(first)+flight::length(second);
            if (length<shortest && sightline(map,wave,from,point,radius) &&
                sightline(map,wave,point,target,radius)) {
                shortest=length;
                best=first;
            }
        }
    }
    return best;
}

struct Pilot {
    sparring::Navigator nav;
    m1::Map map;
    m2::Loadout kit;
    m2::UnitStats stats{kit,rules};
    std::vector<m2::UnitStats> seat_stats;
    std::array<m2::CastPlan,6> blocks{};
    int preferred=5300;
    Vec last_contact{};
    int last_contact_time=-100;
    int blocked_cast_steps=0;

    void initialize(const bot::Match& m) {
        map.cell=m.cell;
        map.grid=m.terrain;
        map.waves=m.waves;
        kit=sparring::read_kit(m.loadouts[m.seat]);
        stats=m2::UnitStats(kit,rules);
        const int groups=m2::group_start_mask(kit);
        for (int i=0; i<kit.cap; ++i)
            if (groups&(1<<i)) blocks[i]=m2::compile_cast(kit,i);
        for (const auto& equipment:m.loadouts) seat_stats.emplace_back(sparring::read_kit(equipment),rules);
        auto carries=[&](M mod){ return std::find(kit.slots.begin(),kit.slots.end(),mod)!=kit.slots.end(); };
        if (carries(M::RAIL_BEAM)) preferred=8500;
        else if (kit.melee==m2::Melee::PILE_BUNKER) preferred=1200;
        else if (carries(M::GRAV_WELL)) preferred=4400;
        else if (carries(M::SHOTGUN_PELLET)) preferred=3400;
    }

    Vec predict(const bot::Match& m, const bot::Unit& foe, int ticks) const {
        const Vec observed{foe.x,foe.y};
        const auto& other=seat_stats[foe.seat];
        Vec glide{foe.vx,foe.vy};
        const int length=flight::length(glide);
        if (length>other.slide) glide=m1::scale(glide,other.slide,length);
        Vec result=observed;
        for (int i=0; i<ticks; ++i) {
            const int ph=foe.ph+i;
            Vec velocity{};
            bool airborne=false;
            if (foe.mode=="QB" && ph>=other.qb_pre && ph<other.qb_pre+other.qb_travel) {
                velocity=m1::scale({foe.aimx,foe.aimy},other.qb_step,1024);
                airborne=ph<other.qb_pre+other.qb_gap_steps;
            } else if (foe.mode=="MELEE" && ph>=other.melee_pre && ph<other.melee_pre+other.melee_active) {
                velocity=m1::scale({foe.aimx,foe.aimy},other.melee_step,1024);
            } else if (foe.mode=="FREE" || foe.mode=="GUARD") {
                velocity=glide;
            }
            const Vec next=result+velocity;
            if ((!airborne && !sparring::floor_at(m,next.x,next.y,0)) ||
                !sightline(map,m.wave,result,next,rules.body_r)) break;
            result=next;
        }
        return result;
    }

    void add_well(const bot::Match& m, Wells& wells, Vec pos, Vec velocity,
                  int age, int start, const m2::Mods& mods) const {
        WellPath field;
        field.ready=start+std::max(0,rules.self_hit_age+1-age);
        field.end=std::min(well_horizon,start+41-age);
        field.radius=flight::modified_radius(2600,mods);
        field.pull=flight::knockback(180,mods);
        const auto& me=m.units[m.seat];
        if (field.ready>=field.end || flight::length(pos-Vec{me.x,me.y})>
            field.radius+2500+well_horizon*flight::length(velocity)) return;
        for (int tick=start; tick<field.end; ++tick) {
            if (tick>start && (velocity.x || velocity.y)) {
                flight::Contact hit;
                flight::terrain_contact(map,sparring::wave_at(m,tick-2),pos,velocity,
                    flight::modified_radius(flight::radius(M::GRAV_WELL),mods),hit);
                if (hit.time.valid()) {
                    if (hit.surface==flight::Surface::boundary) {
                        field.end=tick;
                        break;
                    }
                    pos=pos+m1::scale(velocity,hit.time.n,hit.time.d);
                    velocity={};
                } else {
                    pos=pos+velocity;
                }
            }
            field.positions[tick]=pos;
        }
        if (field.ready<field.end) wells.push_back(field);
    }

    Wells owned_wells(const bot::Match& m) const {
        Wells wells;
        for (const auto& p : m.entities) {
            if (p.owner!=m.seat || p.kind!="GRAV_WELL") continue;
            m2::Mods mods;
            mods.high_impact=p.r>=270 ? 1 : 0;
            add_well(m,wells,{p.x,p.y},{p.vx,p.vy},p.age,0,mods);
        }
        return wells;
    }

    Vec move_near_well(const bot::Match& m, Vec from, Vec motion, int tick) const {
        if (!motion.x && !motion.y) return from;
        auto slide=[&](Vec p, Vec delta) {
            flight::Contact hit;
            flight::terrain_contact(map,sparring::wave_at(m,tick-1),p,delta,rules.body_r,hit);
            // Void and boundaries do not stop bodies. Terrain walls do.
            return p+(hit.time.valid() && hit.surface==flight::Surface::wall
                ? m1::scale(delta,hit.time.n,hit.time.d) : delta);
        };
        const Vec next=slide(from,motion);
        if (next.x==from.x+motion.x && next.y==from.y+motion.y) return next;
        // Approximate the referee's wall slide with the same X/Y order.
        return slide(slide(from,{motion.x,0}),{0,motion.y});
    }

    int well_survival(const bot::Match& m, const Wells& wells, const bot::Action& action,
                      int windup=0, int walk_steps=1) const {
        if (wells.empty()) return well_horizon;
        const auto& me=m.units[m.seat];
        const Vec aim=m1::direction({action.ax,action.ay});
        const Vec walk=m1::direction({action.mx,action.my});
        Vec pos{me.x,me.y};
        const bool melee=action.act==2 && !me.melee_cd;
        const bool boost=action.act==3 && (!me.qb_cd || me.qb_chain_t);
        Vec glide{me.vx,me.vy};
        for (int tick=0; tick<well_horizon; ++tick) {
            Vec force{};
            for (const auto& well : wells) {
                if (tick<well.ready || tick>=well.end) continue;
                const Vec delta=well.positions[tick]-pos;
                const auto distance=m1::dot(delta,delta);
                if (!distance || distance>m1::I64(well.radius)*well.radius) continue;
                const Vec attraction=m1::scale(m1::direction(delta),
                    std::min(well.pull,flight::length(delta)),1024);
                force=force+m1::scale(attraction,stats.force_pct,100);
            }
            Vec movement{};
            int speed=0;
            if (boost && tick>=stats.qb_pre && tick<stats.qb_pre+stats.qb_travel) {
                movement=aim;
                speed=stats.qb_step;
            } else if (melee && tick>=stats.melee_pre && tick<stats.melee_pre+stats.melee_active) {
                movement=aim;
                speed=stats.melee_step;
            } else if (tick<walk_steps && !boost && !melee && !windup) {
                movement=walk;
                speed=me.mode=="GUARD" || action.act==4 ? stats.slide/2 : stats.slide;
            }
            if (tick<me.slow_t) speed=speed*60/100;
            Vec travel=m1::scale(movement,speed,1024);
            if (!boost && !melee && !windup) travel=stats.slide_toward(glide,travel);
            const Vec next=move_near_well(m,pos,travel,tick);
            glide=next-pos;
            pos=next;
            pos=move_near_well(m,pos,force,tick);
            // Assume we might be staggered or still in recovery after leaving
            // the chosen movement, so a planned step can finish safely alone.
            if (!(boost && tick>=stats.qb_pre && tick<stats.qb_pre+stats.qb_gap_steps)) {
                if (!sparring::floor_at(m,pos.x,pos.y,tick)) return tick;
                // The forecast omits body separation and can round differently
                // at a wall, so keep extra room while the field pulls us.
                if ((force.x || force.y) && !safe_footing(m,pos.x,pos.y,tick,320)) return tick;
            }
        }
        return well_horizon;
    }

    bot::Action avoid_well(const bot::Match& m, const Wells& wells, bot::Action action) {
        const auto& me=m.units[m.seat];
        if (wells.empty() || (me.mode!="FREE" && me.mode!="GUARD")) return action;
        const auto windup=action.act==1 && !me.cast_cd && !me.rech_cd ? blocks[me.pc].windup : 0;
        int longest=well_survival(m,wells,action,windup);
        if (longest==well_horizon) return action;
        const bool light_cast=action.act==1 && !windup;
        Vec heading=m1::direction({action.mx,action.my});
        if (!heading.x && !heading.y) heading={1024,0};
        bot::Action best=action;
        int best_retreat=-1;
        for (int angle : {0,22,-22,45,-45,68,-68,90,-90,112,-112,135,-135,158,-158,180}) {
            const Vec move=flight::rotate(heading,angle);
            bot::Action candidate=nav.protect(m,{move.x,move.y,light_cast ? 1 : 0,action.ax,action.ay});
            const int span=well_survival(m,wells,candidate);
            if (span==well_horizon) return candidate;
            if (span<longest) continue;
            // Reaching stronger footing can take more than one walking step.
            // Prefer a direction that continues to escape when we replan.
            const int retreat=candidate.act==3 ? span : well_survival(m,wells,candidate,0,3);
            if (span>longest || retreat>best_retreat) {
                best=candidate;
                longest=span;
                best_retreat=retreat;
            }
        }
        return best;
    }

    bool safe_to_place_well(const bot::Match& m, const m2::CastPlan& plan, Vec origin,
                            Vec direction, bot::Action action, const Wells& active) const {
        Wells projected;
        for (int i=0; i<plan.count; ++i) {
            const auto& shot=plan.shots[i];
            if (shot.module!=M::GRAV_WELL || shot.parent!=-1) continue;
            const Vec aim=m1::direction(direction);
            const Vec branch=m1::direction(flight::rotate(aim,shot.angle));
            const int speed=flight::modified_speed(m2::payload_stats(M::GRAV_WELL).speed,shot.mods);
            const Vec muzzle=origin+m1::scale(aim,rules.body_r,1024);
            add_well(m,projected,muzzle,m1::scale(branch,speed,1024),0,plan.windup,shot.mods);
        }
        if (projected.empty()) return true;
        projected.insert(projected.end(),active.begin(),active.end());
        return well_survival(m,projected,action,plan.windup)==well_horizon;
    }

    Vec guard_direction(const bot::Match& m, Vec here, const bot::Unit& foe) const {
        const auto& me=m.units[m.seat];
        if (me.guard_cd || me.attn<=18) return {};
        m1::geometry::Time earliest;
        Vec direction{};
        const bool vulnerable=me.cast_cd || me.rech_cd || me.attn<48;
        const int lag=m.t-m.seen;
        for (const auto& p : m.entities) {
            if (p.kind!="PULSE_RIFLE" && p.kind!="SHOTGUN_PELLET" &&
                p.kind!="BAZOOKA" && p.kind!="MISSILE" && p.kind!="PROX_MINE") continue;
            if (p.owner==m.seat && p.age<3) continue;
            if (!vulnerable && p.kind!="BAZOOKA" && p.kind!="MISSILE" &&
                !(p.flags&m2::F_HIGH_IMPACT)) continue;
            const Vec velocity{p.vx,p.vy};
            if (!m1::dot(velocity,velocity)) continue;
            const Vec origin{p.x,p.y};
            const Vec current=p.owner==m.seat ? origin : origin+m1::scale(velocity,lag,1);
            const Vec motion=m1::scale(velocity,4,1);
            const auto hit=m1::geometry::circle(current-here,motion,rules.body_r+p.r);
            if (!hit.valid() || 4*hit.n<hit.d || !hit.before(earliest) ||
                !sightline(map,m.wave,origin,here,p.r)) continue;
            earliest=hit;
            direction=current-here;
        }
        // Keeping the shield down retains a chance to meet an imminent melee with our own.
        if (foe.mode=="MELEE" && flight::length({foe.x-me.x,foe.y-me.y})<2700) return {};
        return direction;
    }

    bool phase_path(const bot::Match& m, const m2::Shot& shot, Vec from, Vec aim, int delay) const {
        const Vec heading=m1::direction(flight::rotate(aim,shot.angle));
        const Vec muzzle=from+m1::scale(aim,rules.body_r,1024);
        const int speed=flight::modified_speed(m2::payload_stats(shot.module).speed,shot.mods);
        Vec travel=m1::scale(heading,std::min(8000,7*speed),1024);
        flight::Contact hit;
        flight::terrain_contact(map,m.wave,muzzle,travel,rules.body_r,hit);
        const bool bends=shot.mods.flags&m2::F_RICOCHET;
        if (hit.time.valid()) {
            if (bends || hit.surface==flight::Surface::boundary) return false;
            travel=m1::scale(travel,hit.time.n,hit.time.d);
        }
        const int steps=std::max(1,(flight::length(travel)+199)/200);
        for (int i=0; i<=steps; ++i) {
            const Vec p=muzzle+m1::scale(travel,i,steps);
            // The anchor can relocate us at any contact along the ray.
            const int wiggle=bends ? std::min(2200,flight::length(p-muzzle)/3) : 0;
            if (!safe_footing(m,p.x,p.y,delay+12,300+wiggle)) return false;
        }
        return true;
    }

    bool safe_cast(const bot::Match& m, const m2::CastPlan& plan, Vec from, Vec aim) const {
        if (plan.windup && !safe_footing(m,from.x,from.y,plan.windup+5,450)) return false;
        const Vec heading=m1::direction(aim);
        for (int i=0; i<plan.count; ++i) {
            const auto& shot=plan.shots[i];
            if (shot.module==M::PHASE_ANCHOR &&
                (shot.parent!=-1 || !phase_path(m,shot,from,heading,plan.windup))) return false;
        }
        return true;
    }

    bot::Action aim_cast(const bot::Match& m, const bot::Unit& foe, const m2::CastPlan& plan,
                         bot::Action action, const Wells& active) const {
        const auto& me=m.units[m.seat];
        const Vec here{me.x,me.y};
        const Vec enemy{foe.x,foe.y};
        const auto& shot=plan.shots[0];
        const auto& payload=m2::payload_stats(shot.module);
        const int slide=me.slow_t ? stats.slide*60/100 : stats.slide;
        const Vec origin=plan.windup ? here :
            here+stats.slide_toward({me.vx,me.vy},m1::scale(m1::direction({action.mx,action.my}),slide,1024));
        const int dist=flight::length(enemy-origin);
        const int range=flight::modified_range(payload.range,shot.mods,100);
        const int speed=flight::modified_speed(payload.speed,shot.mods);
        const int age=m.t-foe.seen_t+plan.windup;
        int lead=speed ? std::max(0,dist-900)/speed : 0;
        if (shot.module==M::MISSILE) lead=std::min(lead,4);
        if (shot.module==M::PHASE_ANCHOR) lead=0;
        const Vec target=predict(m,foe,std::min(12,age+lead));
        Vec aim=target-origin;
        const int radius=flight::modified_radius(flight::radius(shot.module),shot.mods);
        bool open=sightline(map,m.wave,origin,target,radius);
        if (!open && sightline(map,m.wave,origin,enemy,radius)) {
            aim=enemy-origin;
            open=true;
        }
        if ((shot.mods.flags&m2::F_RICOCHET) && (!open || foe.guard_t)) {
            const Vec bank=bank_direction(map,m.wave,origin,target,radius);
            if (bank.x || bank.y) { aim=bank; open=true; }
        }
        aim=flight::rotate(aim,-shot.angle);
        if (!aim.x && !aim.y) aim={me.aimx,me.aimy};
        int reach=range ? range+600 : 6800;
        if (shot.module==M::PROX_MINE) reach=4300;
        if (shot.module==M::PRISM_WALL) reach=9500;
        if (shot.module==M::PHASE_ANCHOR) reach=9500;
        const bool blast_safe=shot.module!=M::BAZOOKA ||
            dist>flight::modified_radius(1600,shot.mods)+550;
        bool fire=plan.count==0 || (open && dist<=reach && blast_safe);
        Vec approved=aim;
        const bool stationary=origin.x==here.x && origin.y==here.y;
        auto safe_aim=[&](Vec direction) {
            return safe_cast(m,plan,origin,direction) &&
                (stationary || safe_cast(m,plan,here,direction)) &&
                safe_to_place_well(m,plan,origin,direction,action,active);
        };
        if (fire && !safe_aim(approved)) {
            fire=false;
            // These payloads can still control nearby space with a safer angle.
            if ((shot.module==M::PHASE_ANCHOR && dist>1800) || shot.module==M::GRAV_WELL) {
                for (int offset : {-15,15,-30,30,-45,45}) {
                    approved=flight::rotate(aim,offset);
                    if (safe_aim(approved)) { fire=true; break; }
                }
            }
        }
        action.act=fire ? 1 : 0;
        action.ax=fire ? approved.x : aim.x;
        action.ay=fire ? approved.y : aim.y;
        return action;
    }

    bot::Action decide(const bot::Match& m, const bot::Unit* foe) {
        const auto& me=m.units[m.seat];
        const Vec here{me.x,me.y};
        const Vec center{m.cols*m.cell/2,m.rows*m.cell/2};
        if (!foe) {
            Vec search=m.t-last_contact_time<30 ? last_contact : center;
            if (flight::length(search-here)<650)
                search=center+Vec{(m.t/35)%2 ? 1500 : -1500,((m.t/70)%2 ? 850 : -850)};
            const Dir route=nav.approach(m,search.x,search.y);
            return {route.x,route.y,0,search.x-me.x,search.y-me.y};
        }

        const int lag=m.t-foe->seen_t;
        const Vec target=predict(m,*foe,lag);
        const Vec delta=target-here;
        const int dist=flight::length(delta);
        const bool open=sightline(map,m.wave,here,target);
        const int stagger=foe->mode=="STAGGER" ? foe->stagger_t-lag : 0;
        const int approach_reach=stats.reach+stats.melee_step;
        const bool need_close_range=blocked_cast_steps>=8;
        const bool pursue=stagger>stats.melee_pre || need_close_range ||
            (dist<preferred+1300 && foe->attn<22);
        if (open && !me.melee_cd && dist<=approach_reach &&
            (stagger>stats.melee_pre || foe->guard_t>lag ||
             ((foe->attn<27 || need_close_range) && dist<=stats.reach))) {
            const Vec intercept=predict(m,*foe,lag+std::min(4,stats.melee_pre))-here;
            return {0,0,2,intercept.x,intercept.y};
        }
        if (open && (!me.qb_cd || me.qb_chain_t) && stagger>stats.melee_pre+stats.qb_duration() &&
            dist>approach_reach+700 && dist<=approach_reach+stats.qb_step*stats.qb_travel+650)
            return {delta.x,delta.y,3,delta.x,delta.y};

        Dir desired;
        if (!open || pursue || dist>preferred+2200) {
            desired=nav.approach(m,target.x,target.y);
        } else {
            const auto forward=m1::direction(delta);
            const int radial=std::clamp(dist-preferred,-2000,2000);
            const int tangent=1250;
            desired={(forward.x*radial-forward.y*tangent)/1024,
                     (forward.y*radial+forward.x*tangent)/1024};
        }
        const Vec guard=guard_direction(m,here,*foe);
        if (guard.x || guard.y) return {desired.x,desired.y,4,guard.x,guard.y};
        const bool ready=!me.cast_cd && !me.rech_cd;
        return {desired.x,desired.y,ready ? 1 : 0,delta.x,delta.y};
    }

    bot::Action operator()(const bot::Match& m) {
        if (m.t==0) initialize(m);
        const auto& me=m.units[m.seat];
        const auto* foe=bot::nearest_visible(m);
        if (foe) { last_contact={foe->x,foe->y}; last_contact_time=foe->seen_t; }
        const auto wanted=me.mode=="FREE" ? decide(m,foe) : bot::Action{};
        auto action=nav.protect(m,wanted);
        const auto wells=owned_wells(m);
        action=avoid_well(m,wells,action);
        if (foe && action.act==1 && !me.cast_cd && !me.rech_cd) {
            action=aim_cast(m,*foe,blocks[me.pc],action,wells);
            blocked_cast_steps=action.act==1 ? 0 : std::min(8,blocked_cast_steps+1);
        } else if (!foe) {
            blocked_cast_steps=0;
        }
        return action;
    }
};
}

int main() { return bot::run(Pilot{}); }
