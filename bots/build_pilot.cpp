// Lab pilot for comparing loadouts. All seats get the same policy and only
// use the information available in their own OVERCLOCK observation.
#include "navigation.hpp"
#include "../core/m2_engine.hpp"

namespace {
using namespace navigation;
using m1::Vec;
using M = m2::Module;

m2::Loadout equipment(const bot::Loadout& wire) {
    std::ostringstream row;
    row << "LOADOUT 0 " << wire.frame_id << ' ' << wire.booster_id << ' ' << wire.chip_id
        << ' ' << wire.melee_id << ' ' << wire.os[0] << ' ' << wire.os[1] << ' ' << wire.cap;
    for (const auto& slot : wire.slots) row << ' ' << slot;
    return m2::parse_loadout(row.str(),0);
}

bool safe_landing(const bot::Match& m, Vec from, Vec delta, int distance) {
    const auto landing=from+m1::scale(m1::direction(delta),distance,1024);
    return floor_at(m,landing.x,landing.y,10);
}

bool sightline(const bot::Match& m, Vec a, Vec b) {
    const Vec delta=b-a;
    const int steps=std::max(1,std::max(std::abs(delta.x),std::abs(delta.y))/180);
    for (int i=1; i<=steps; ++i) {
        Vec p=a+m1::scale(delta,i,steps);
        if (p.x<0 || p.y<0 || p.x>=m.cols*m.cell || p.y>=m.rows*m.cell) return false;
        int x=p.x/m.cell, y=p.y/m.cell;
        if (m.terrain[y][x]=='#' && (m.waves[y][x]=='.' || m.waves[y][x]-'0'>m.wave)) return false;
    }
    return true;
}

// Mirror the target across a nearby exposed tile face. The ray must reach
// the face and leave it through open space to be a useful bank shot.
Vec bank_direction(const bot::Match& m, Vec from, Vec target) {
    int shortest=15000;
    Vec best{};
    for (int y=0; y<m.rows; ++y) for (int x=0; x<m.cols; ++x) {
        if (m.terrain[y][x]!='#') continue;
        const char wave=m.waves[y][x];
        if (wave!='.' && wave-'0'<=m.wave) continue;
        for (int face=0; face<4; ++face) {
            const bool vertical=face<2;
            const int wall=(vertical?x:y)*m.cell + ((face&1)?m.cell+90:-90);
            const int start=vertical?from.x:from.y, end=vertical?target.x:target.y;
            if ((face&1) ? (start<=wall || end<=wall) : (start>=wall || end>=wall)) continue;
            int across=2*wall-start-end;
            if (!across) continue;
            int tangent=vertical?from.y:from.x;
            tangent+=int(m1::I64(vertical?target.y-from.y:target.x-from.x)*(wall-start)/across);
            const int lower=(vertical?y:x)*m.cell;
            if (tangent<lower || tangent>lower+m.cell) continue;
            Vec point=vertical?Vec{wall,tangent}:Vec{tangent,wall};
            Vec first=point-from, second=target-point;
            int length=distance_mm(first.x,first.y)+distance_mm(second.x,second.y);
            if (length<shortest && sightline(m,from,point) && sightline(m,point,target)) {
                best=first;
                shortest=length;
            }
        }
    }
    return best;
}

struct Pilot {
    m2::Loadout kit;
    std::array<m2::CastPlan,6> blocks{};
    int preferred=5500;
    int melee_windup=0, melee_range=0;

    void initialize(const bot::Loadout& wire) {
        kit=equipment(wire);
        const m2::UnitStats chassis(kit,m2::match_config());
        melee_windup=chassis.melee_pre;
        melee_range=chassis.reach;
        for (int i=0; i<kit.cap; ++i) blocks[i]=m2::compile_cast(kit,i);
        auto carries=[&](M module){ return std::find(kit.slots.begin(),kit.slots.end(),module)!=kit.slots.end(); };
        if (carries(M::RAIL_BEAM)) preferred=8500;
        else if (kit.melee==m2::Melee::PILE_BUNKER) preferred=1200;
        else if (carries(M::GRAV_WELL)) preferred=4400;
    }

    bot::Action operator()(const bot::Match& m) {
        const auto& me=m.units[m.seat];
        if (m.t==0) initialize(m.loadouts[m.seat]);
        const auto* enemy=bot::nearest_visible(m);
        if (me.mode!="FREE") return {};
        Vec here{me.x,me.y}, center{m.cols*m.cell/2-me.x,m.rows*m.cell/2-me.y};
        if (!enemy) {
            auto route=steer(m,{center.x,center.y});
            return {route.x,route.y,0,center.x,center.y};
        }
        Vec delta{enemy->x-me.x,enemy->y-me.y};
        const int dist=std::max(1,distance_mm(delta.x,delta.y));
        const auto& plan=blocks[me.pc];
        auto shot=plan.shots[0];
        auto stats=m2::payload_stats(shot.module);
        int lead=std::clamp(m.t-enemy->seen_t+plan.windup+(stats.speed?dist/stats.speed:0),0,9);
        Vec aim{delta.x+enemy->vx*lead,delta.y+enemy->vy*lead};
        if (shot.module==M::PHASE_ANCHOR) aim=delta;
        bool open=sightline(m,here,{enemy->x,enemy->y});
        if ((shot.mods.flags & m2::F_RICOCHET) && (!open || enemy->guard_t)) {
            Vec bank=bank_direction(m,here,{enemy->x,enemy->y});
            if (bank.x || bank.y) aim=bank;
        }
        if (shot.angle==-14) { // Align the first barrel of a double salvo.
            aim={aim.x*970/1000-aim.y*242/1000,aim.x*242/1000+aim.y*970/1000};
        }
        const bool pile=kit.melee==m2::Melee::PILE_BUNKER;
        const int melee_reach=kit.melee==m2::Melee::PULSE_BLADE ? 2000 : melee_range;
        Vec strike=delta;
        if (pile) {
            const int horizon=m.t-enemy->seen_t+melee_windup;
            if (enemy->stagger_t<=horizon)
                strike=strike+Vec{enemy->vx*horizon,enemy->vy*horizon};
        }
        const bool in_reach=pile ? m1::dot(strike,strike)<=m1::I64(melee_reach)*melee_reach : dist<=melee_reach;
        if (in_reach && !me.melee_cd &&
            (enemy->mode=="STAGGER" || enemy->guard_t || (enemy->attn<26 && dist<1500)))
            return {0,0,2,strike.x,strike.y};
        const bool pursue=enemy->mode=="STAGGER";
        const int radial=std::clamp(dist-(pursue?900:preferred),-2000,2000);
        const int tangent=pursue || dist>preferred+2200 ? 0 : 1250;
        const auto forward=m1::direction(delta);
        Dir desired{(forward.x*radial-forward.y*tangent)/1024,(forward.y*radial+forward.x*tangent)/1024};
        if (!open && radial>0) desired=approach(m,me,*enemy);
        if (!floor_at(m,me.x,me.y,30)) desired={center.x,center.y};
        auto route=steer(m,desired);
        if (pursue && !me.qb_cd && dist>melee_reach && dist<5600 &&
            clear_route(m,route,kit.booster==m2::Booster::ASSAULT_BOOSTER?3200:(kit.booster==m2::Booster::QUICK_BOOSTER?1100:2400)))
            return {0,0,3,route.x,route.y};
        if (!me.guard_cd && (me.cast_cd || me.rech_cd) && me.attn>18) {
            for (const auto& p : m.entities) {
                if (p.owner==m.seat || p.kind=="GRAV_WELL") continue;
                Vec offset{p.x-me.x,p.y-me.y}, velocity{p.vx,p.vy};
                if (m1::dot(offset,velocity)>=0 || m1::dot(velocity,velocity)==0) continue;
                auto contact=m1::geometry::circle(offset,m1::scale(velocity,3,1),520+p.r);
                if (contact.valid()) return {route.x,route.y,4,offset.x,offset.y};
            }
        }
        bool fire=dist<=std::max(7000,stats.range) || shot.module==M::PRISM_WALL || shot.module==M::DRONE_POD;
        if (shot.module==M::PHASE_ANCHOR) fire=safe_landing(m,here,aim,5650);
        return {route.x,route.y,fire?1:0,aim.x,aim.y};
    }
};
}

int main() { return bot::run(Pilot{}); }
