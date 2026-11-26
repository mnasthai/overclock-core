#include "sparring_navigation.hpp"

namespace {
using sparring::Dir;
using sparring::distance_mm;
using m1::Vec;

bool firing_lane(const bot::Match& m, Vec from, Vec to) {
    const Vec delta=to-from;
    const int steps=std::max(1,(std::max(std::abs(delta.x),std::abs(delta.y))+199)/200);
    for (int i=1; i<=steps; ++i) {
        const Vec p=from+m1::scale(delta,i,steps);
        if (p.x<0 || p.y<0 || p.x>=m.cols*m.cell || p.y>=m.rows*m.cell) return false;
        const int col=p.x/m.cell, row=p.y/m.cell;
        const char wave=m.waves[row][col];
        if (m.terrain[row][col]=='#' && (wave=='.' || wave-'0'>m.wave)) return false;
    }
    return true;
}

Vec incoming_heavy_shot(const bot::Match& m, Vec here,const m2::UnitStats& stats) {
    const int lag=m.t-m.seen;
    for (const auto& shot : m.entities) {
        if (shot.owner==m.seat || (shot.kind!="BAZOOKA" && shot.kind!="MISSILE")) continue;
        const Vec velocity{shot.vx,shot.vy};
        const Vec origin{shot.x,shot.y};
        const Vec current=origin+m1::scale(velocity,lag,1);
        if (!m1::dot(velocity,velocity) || !firing_lane(m,origin,here)) continue;
        const int steps=stats.qb_pre+(m.units[m.seat].qb_chain_t ? 1 : stats.qb_bullet_steps);
        const auto hit=m1::geometry::circle(current-here,m1::scale(velocity,steps,1),400+shot.r);
        if (hit.valid() && steps*hit.n>=stats.qb_pre*hit.d) return velocity;
    }
    return {};
}

struct Striker {
    sparring::Navigator nav;
    m2::UnitStats stats{m2::Loadout{},sparring::rules};

    bot::Action decide(const bot::Match& m) {
        const auto& me=m.units[m.seat];
        const Vec here{me.x,me.y};
        const Vec center{m.cols*m.cell/2,m.rows*m.cell/2};
        const auto* target=bot::nearest_visible(m);
        if (!target) {
            const Dir route=nav.approach(m,center.x,center.y);
            return {route.x,route.y,0,center.x-me.x,center.y-me.y};
        }

        const Vec foe{target->x,target->y};
        const Vec delta=foe-here;
        const int dist=distance_mm(delta.x,delta.y);
        const int lag=m.t-target->seen_t;
        const int lead=std::min(10,lag+std::max(0,(dist-480)/1050));
        const Vec predicted=foe+m1::scale({target->vx,target->vy},lead,1);
        const bool open=firing_lane(m,here,foe);
        const Vec aim=(firing_lane(m,here,predicted) ? predicted : foe)-here;
        const int stagger=target->mode=="STAGGER" ? target->stagger_t-lag : 0;
        const int melee_reach=stats.reach+stats.melee_step;
        const int melee_windup=stats.melee_pre;
        const bool boost_ready=!me.qb_cd || me.qb_chain_t;
        if (open && !me.melee_cd && stagger>melee_windup && dist<=melee_reach)
            return {0,0,2,delta.x,delta.y};
        if (open && boost_ready && stagger>melee_windup+stats.qb_duration() &&
            dist>=melee_reach+800 && dist<=melee_reach+stats.qb_step*stats.qb_travel+100)
            return {delta.x,delta.y,3,delta.x,delta.y};

        Dir desired;
        if (!open || stagger>melee_windup || dist>7300) {
            desired=nav.approach(m,foe.x,foe.y);
        } else {
            const Vec toward=m1::direction(delta);
            const int radial=std::clamp(dist-5500,-1800,1800);
            const int tangent=1400;
            desired={(toward.x*radial-toward.y*tangent)/1024,
                     (toward.y*radial+toward.x*tangent)/1024};
        }
        if (boost_ready && me.attn>=30) {
            const Vec incoming=incoming_heavy_shot(m,here,stats);
            Vec dodge{-incoming.y,incoming.x};
            if (dodge.x || dodge.y) {
                if (m1::dot(dodge,center-here)<0) dodge=m1::scale(dodge,-1,1);
                return {desired.x,desired.y,3,dodge.x,dodge.y};
            }
        }
        const bool fire=open && dist<=8500 && !me.cast_cd && !me.rech_cd;
        return {desired.x,desired.y,fire ? 1 : 0,aim.x,aim.y};
    }

    bot::Action operator()(const bot::Match& m) {
        if (m.t==0) stats=m2::UnitStats(sparring::read_kit(m.loadouts[m.seat]),sparring::rules);
        const auto& me=m.units[m.seat];
        return nav.protect(m,me.mode=="FREE" ? decide(m) : bot::Action{});
    }
};
}

int main() { return bot::run(Striker{}); }
