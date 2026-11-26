#include "../bots/sparring_navigation.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using m1::Vec;

void check(bool condition,const char* message) {
    if (!condition) throw std::runtime_error(message);
}

m1::Map flat() {
    m1::Map map;
    map.id="sparring_fixture";
    map.grid.assign(20,std::string(28,'.'));
    map.waves=map.grid;
    return map;
}

void advance(m2::World& world,bot::Action action={}) {
    world.advance({m1::Action{action.mx,action.my,action.act,action.ax,action.ay},{},{},{}});
}

void commit(m2::World& world,bot::Action action,int steps) {
    advance(world,action);
    for (int i=1;i<steps && !world.done;++i) advance(world);
}

struct Duel {
    m2::World world;
    bot::Match match;
    sparring::Navigator navigator;

    Duel(const m1::Map& map,Vec start,m2::Loadout kit={},m1::Config cfg={})
        : world(map,{kit,m2::Loadout{}},{start,{11500,5250}},cfg) {
        match.cell=map.cell;
        match.cols=map.cols();
        match.rows=map.rows();
        match.shrink_start=cfg.shrink_start;
        match.shrink_every=cfg.shrink_every;
        match.terrain=map.grid;
        match.waves=map.waves;
        match.loadouts.resize(2);
        for (int i=0;i<2;++i) {
            const auto line=m2::loadout_line(world.loadout(i),i);
            check(bot::parse_loadout(line,i,match.loadouts[i])==bot::LoadoutFormat::hardware,"test loadout");
        }
    }

    const bot::Match& observe() {
        const auto& now=world.now();
        match.t=now.t;
        match.wave=now.wave;
        match.seen=now.units[0].seen_t;
        match.units.clear();
        for (int i=0;i<2;++i) {
            const auto& u=i==0 ? now.units[i] : world.at(match.seen).units[i];
            match.units.push_back({u.seat,u.alive,u.alive,u.x,u.y,u.vx,u.vy,u.aimx,u.aimy,u.ap,u.attn,
                u.mode,u.ph,u.pc,u.cast_cd,u.rech_cd,u.qb_cd,u.guard_cd,u.melee_cd,u.stagger_t,u.slow_t,
                u.guard_t,u.qb_iframe});
        }
        return match;
    }

    bot::Action protect(bot::Action action={}) {
        return navigator.protect(observe(),action);
    }
};

constexpr bot::Action qb{0,0,3,1,0};
constexpr bot::Action melee{0,0,2,1,0};

void evacuates_while_idle() {
    auto map=flat();
    for (int y=5;y<15;++y) map.grid[y][7]='#';
    for (int y=8;y<12;++y) map.waves[y].replace(0,7,7,'0');
    m1::Config cfg;
    cfg.shrink_start=8;
    Duel test(map,{3100,5250},{},cfg);
    auto idle=test.world;
    commit(idle,{},cfg.shrink_start+1);
    check(idle.reason=="ABYSS","idle fixture must fall in the first collapse");

    while (!test.world.done && test.world.now().t<=cfg.shrink_start)
        advance(test.world,test.protect());
    check(test.world.now().wave==0 && test.world.now().units[0].alive,
        "idle pilot must reach safe floor with a wall between it and the center");
}

void leaves_before_the_only_bridge_collapses() {
    auto map=flat();
    for (int y=0; y<map.rows(); ++y) {
        map.waves[y].replace(0,9,9,'1');   // This island outlives its bridge.
        map.waves[y].replace(9,3,3,'0');
        if (y<8 || y>12) map.grid[y].replace(9,3,3,'~');
    }
    m1::Config cfg;
    cfg.shrink_start=18;
    Duel test(map,{3250,5250},{},cfg);
    while (!test.world.done && test.world.now().t<=cfg.shrink_start)
        advance(test.world,test.protect());
    const auto& unit=test.world.now().units[0];
    check(unit.alive && unit.x>=6000,"pilot must leave the island while its bridge still exists");
}

void exits_a_narrow_ledge_beside_a_wall() {
    // A corner from the final wave on the broken bridge. The body fits along
    // the lip, but the cell centres directly beside the wall do not.
    auto map=flat();
    map.grid[9].replace(15,3,3,'#');
    for (int y=11;y<map.rows();++y) map.grid[y].assign(map.cols(),'~');
    map.waves[10].assign(map.cols(),'0');
    map.waves[9].assign(map.cols(),'0');
    auto cfg=m2::match_config();
    cfg.shrink_start=18;
    Duel test(map,{7574,5421},{},cfg);
    while (!test.world.done && test.world.now().t<=cfg.shrink_start)
        advance(test.world,test.protect());
    check(test.world.now().units[0].alive && test.world.now().units[0].y<4500,
          "pilot must leave the lip around a wall before the floor collapses");
}

void avoids_wall_shortened_qb() {
    auto map=flat();
    for (int y=8;y<=12;++y) {
        map.grid[y][5]='~';
        map.grid[y][6]='#';
    }
    Duel test(map,{1750,5250});
    auto unchecked=test.world;
    commit(unchecked,qb,5);
    check(unchecked.reason=="ABYSS","wall must shorten the uncontrolled QB into the pit");

    commit(test.world,test.protect(qb),5);
    check(test.world.now().units[0].alive,"pilot must avoid a QB with an unsafe actual landing");
}

void keeps_legal_gap_crossing() {
    auto map=flat();
    for (int y=8;y<=12;++y) map.grid[y].replace(5,2,2,'~');
    Duel test(map,{1750,5250});
    const auto action=test.protect(qb);
    check(action.act==3,"pilot must allow a QB that can cross the gap");
    advance(test.world,action);
    for (int i=0;i<2;++i) {
        advance(test.world);
        const auto& snapshot=test.world.now();
        const auto& unit=snapshot.units[0];
        check(unit.alive && map.tile_at(unit.pos(),snapshot.wave)=='~',"QB may cross the gap on either of its first two steps");
    }
    advance(test.world);
    const auto& landing=test.world.now().units[0];
    check(landing.alive && landing.x>=3500,"QB must land on the far deck on its last movement step");
}

void avoids_mid_lunge_fall() {
    auto map=flat();
    map.grid[10][12]='~';
    m2::Loadout kit;
    kit.booster=m2::Booster::ASSAULT_BOOSTER;
    Duel test(map,{5500,5250},kit);
    auto unchecked=test.world;
    commit(unchecked,melee,16);
    check(unchecked.reason=="ABYSS","first blade movement must fall despite a dry nominal endpoint");

    commit(test.world,test.protect(melee),16);
    check(test.world.now().units[0].alive,"pilot must avoid a blade that crosses a pit between active steps");
}

void keeps_safe_moving_shot() {
    Duel test(flat(),{6500,5250});
    const Vec target{9000,4500};
    const auto route=test.navigator.approach(test.observe(),target.x,target.y);
    advance(test.world,test.protect({route.x,route.y,1,1,0}));
    const auto& snapshot=test.world.now();
    const Vec movement=snapshot.units[0].pos()-Vec{6500,5250};
    check(m1::dot(movement,target-Vec{6500,5250})>0,"pilot must keep moving toward a safe target");
    check(!snapshot.events.empty() && snapshot.events.front().code==1,"pilot must keep a safe moving shot");
}

void leaves_room_to_brake() {
    // A seeded deck duel reached this approach to the northern pit at full speed.
    auto map=flat();
    for (int row:{5,6}) map.grid[row].replace(22,4,4,'~');
    Duel test(map,{12163,3903});
    test.observe();
    auto& me=test.match.units[0];
    me.vx=43; me.vy=-377;
    const auto shot=test.navigator.protect(test.match,{-724,-724,1,-1,0});
    m2::UnitStats stats(test.world.loadout(0),{});
    const auto wanted=m1::scale(m1::direction({shot.mx,shot.my}),stats.slide,1024);
    const auto drift=stats.slide_toward({me.vx,me.vy},wanted);
    const auto next=Vec{me.x,me.y}+drift;
    const auto stop=next+stats.slide_toward(drift,{});
    check(shot.act==1 && map.tile_at(next,-1)!='~' && map.tile_at(stop,-1)!='~',
        "moving fire must retain enough clearance to stop on the following step");
}
}

int main() {
    try {
        evacuates_while_idle();
        leaves_before_the_only_bridge_collapses();
        exits_a_narrow_ledge_beside_a_wall();
        avoids_wall_shortened_qb();
        keeps_legal_gap_crossing();
        avoids_mid_lunge_fall();
        keeps_safe_moving_shot();
        leaves_room_to_brake();
        std::cout << "sparring navigation checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
