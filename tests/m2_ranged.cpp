// Exercise the stage-6 subsystem with controlled body poses. Hit callbacks are
// inspected before hardware mitigation; world tests cover final AP/ACS and KOs.
#include "../core/m2_engine.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using m1::Vec;
using M=m2::Module;
using m2::CastPlan;
void require(bool condition,const char* message) {
    if (!condition) throw std::runtime_error(message);
}
CastPlan plan(std::initializer_list<M> slots) {
    m2::Loadout kit;
    kit.cap=std::max(3,int(slots.size()));
    kit.slots.fill(M::EMPTY);
    std::copy(slots.begin(),slots.end(),kit.slots.begin());
    return m2::compile_cast(kit,0);
}
struct Arena {
    struct Frame {
        int wave=-1;
        std::vector<m1::Unit> units;
        std::vector<m1::Entity> entities;
        std::vector<m1::Event> events;
    } s,prev;
    struct Hit { m1::Event e; int distance,base,jam; bool emp; };
    struct Force { int actor,target; Vec displacement; };
    std::vector<Hit> hits;
    std::vector<Force> forces;
    std::vector<Vec> teleports,recoils;
    m1::Map map;
    m1::Config cfg;
    m2::Ranged ranged;
    int tick=0, primary_blocks=0;
    void primary_block(int) { ++primary_blocks; }
    std::array<int,4> shields{},range_percent{100,100,100,100};
    std::array<bool,4> iframes{};

    explicit Arena(int players=2) {
        map.grid.assign(32,std::string(96,'.'));
        map.waves=map.grid;
        s.units.resize(players);
        for (int i=0;i<players;++i) {
            auto& u=s.units[i];
            u.seat=i; u.x=i ? 35000 : 2000; u.y=5000; u.aimx=i ? -1024 : 1024;
        }
        prev=s;
    }
    void place(int i,int x,int y) { s.units[i].x=x; s.units[i].y=y; }
    int guard(int i) const { return shields[i]; }
    bool iframe(int i) const { return iframes[i]; }
    int range_pct(int i) const { return range_percent[i]; }
    int structure_damage(int,int damage) const { return damage; }
    void hit(m1::Event e,int distance,int base,int jam,bool emp) { hits.push_back({e,distance,base,jam,emp}); }
    void force(int a,int b,Vec d) { forces.push_back({a,b,d}); }
    void teleport(int,Vec dest,int) { teleports.push_back(dest); }
    void recoil(int,Vec move) { recoils.push_back(move); }
    void reveal(int) {}
    void advance(const std::array<const CastPlan*,4>& plans) {
        s.events.clear();
        ranged.step(*this,plans);
        ++tick;
        prev=s;
    }
    void step(const CastPlan* left=nullptr,const CastPlan* right=nullptr) { advance({left,right,nullptr,nullptr}); }
    void wait(int n) { while (n-->0) step(); }
    const m1::Event* event(int code) const {
        for (const auto& e:s.events) if (e.code==code) return &e;
        return nullptr;
    }
    const m1::Entity* first(M kind) const {
        for (const auto& e:s.entities) if (e.kind==m2::name(kind)) return &e;
        return nullptr;
    }
    int count(M kind) const {
        return int(std::count_if(s.entities.begin(),s.entities.end(),[&](const auto& e){return e.kind==m2::name(kind);}));
    }
    void vertical_wall(int x) {
        for (auto& row:map.grid) row[x/map.cell]='#';
    }
};

void distance_and_mods() {
    auto rifle=plan({M::PULSE_RIFLE});
    for (auto row:std::array<std::array<int,3>,4>{{{6000,4,12},{8000,2,7},{9000,1,4},{9001,1,0}}}) {
        Arena a;
        a.place(1,2400+480+row[0],5000); a.step(&rifle); a.wait(11);
        require(a.hits.size()==1,"one rifle contact");
        const auto& h=a.hits[0];
        require(h.distance==row[0] && h.e.dmg==row[1] && h.e.imp==row[2] &&
                h.e.code==(row[0]>9000 ? 4 : 3),"rifle uses swept contact distance");
    }
    Arena a;
    auto cluster=plan({M::SHOTGUN_PELLET,M::HIGH_IMPACT});
    a.place(1,3100,5000); a.step(&cluster);
    require(a.hits.size()==3,"three independent pellets");
    for (const auto& h:a.hits)
        require(h.e.dmg==3 && h.e.imp==16 && h.jam==0 && !h.emp && h.base==10,"additive pellet effects shared");

    Arena b;
    auto fast=plan({M::PULSE_RIFLE,M::HIGH_VEL});
    b.step(&fast);
    const auto& p=b.s.entities.at(0);
    require(p.vx==1522 && p.dist_traveled==1522 && p.flags==0,"speed and flags");
    b.place(1,7400,5000); b.wait(3);
    require(b.hits.size()==1 && b.hits[0].e.imp==12,"speed leaves impact unchanged");
    Arena c; c.range_percent[0]=85;
    c.place(1,2400+480+7651,5000); c.step(&rifle); c.wait(9);
    require(c.hits.size()==1 && c.hits[0].e.code==4,"range percentage scales both thresholds");
}

void fuses_and_shields() {
    auto breach=plan({M::PULSE_RIFLE,M::TRIG_IMPACT,M::BAZOOKA});
    Arena a;
    a.place(1,4400,5000); a.shields[1]=5;
    a.step(&breach);
    auto child=a.first(M::BAZOOKA);
    require(child && child->age==0 && child->x==3320 && child->vx==520,"child waits at shield contact");
    require(a.event(9) && a.event(9)->aux==1 && a.hits.size()==1 && a.hits[0].e.code==5,"shield triggers impact");
    a.wait(2);
    require(a.hits.size()==2 && a.hits.back().e.code==3 && a.hits.back().e.imp==42,"child flies inside shield");
    Arena own;
    own.step(&breach); own.wait(2);
    own.place(0,7400,5000); own.s.units[0].aimx=-1024;
    own.prev.units[0]=own.s.units[0]; own.shields[0]=5; own.step();
    require(!own.event(9) && own.hits.size()==1 && own.hits[0].e.code==5 &&
            own.hits[0].e.target==0,"own shield intercepts an old carrier without triggering its enemy-shield fuse");

    auto timer=plan({M::PULSE_RIFLE,M::TRIG_TIMER,M::BAZOOKA});
    Arena b; b.step(&timer); b.wait(8);
    require(!b.first(M::BAZOOKA),"timer cannot fire early");
    b.step(); child=b.first(M::BAZOOKA);
    require(child && child->age==0 && child->x==12900 && b.event(9)->aux==1,"timer after ten moves");
    require(b.first(M::PULSE_RIFLE) && !(b.first(M::PULSE_RIFLE)->flags&m2::F_TRIGGER),"timer consumed once");
    b.step(); require(b.first(M::BAZOOKA)->age==1,"child first movement next step");

    auto trail=plan({M::MISSILE,M::TRIG_TRAIL,M::PROX_MINE});
    Arena c; c.step(&trail); c.wait(5);
    require(c.event(9) && c.first(M::PROX_MINE)->vx<0 && c.first(M::PROX_MINE)->age==0,"trail fires behind");
    c.wait(6);
    require(c.event(9) && c.count(M::PROX_MINE)==2,"second trail child");
    c.wait(6); require(!c.event(9),"trail stops after two children");

    auto shotgun=plan({M::SHOTGUN_PELLET,M::TRIG_IMPACT,M::RAIL_BEAM});
    Arena burst; burst.place(1,3100,5000); burst.step(&shotgun);
    int beams=0, triggers=0;
    for (const auto& e:burst.s.events) {
        if (e.code==1 && e.source_id=="RAIL_BEAM") ++beams;
        if (e.code==9 && e.aux==1) ++triggers;
    }
    require(beams==1 && triggers==1,"three colliding shotgun pellets share one funded beam");
    auto light_trail=plan({M::SHOTGUN_PELLET,M::TRIG_TRAIL,M::PROX_MINE});
    Arena shared; shared.step(&light_trail); shared.wait(5);
    require(shared.count(M::PROX_MINE)==1,"first trail time releases only once across siblings");
    shared.wait(6);
    require(shared.count(M::PROX_MINE)==2,"second trail time releases only once across siblings");
    auto heavy_trail=plan({M::SHOTGUN_PELLET,M::TRIG_TRAIL,M::GRAV_WELL});
    Arena limited; limited.step(&heavy_trail); limited.wait(11);
    require(limited.count(M::GRAV_WELL)==1,"heavy trail cannot release twice");

    Arena independent; independent.place(1,36000,10500);
    independent.step(&light_trail,&light_trail); independent.step(&light_trail);
    std::array<int,2> releases{};
    for (int t=2;t<13;++t) {
        independent.step();
        for (const auto& e:independent.s.events) if (e.code==9) ++releases[e.actor];
    }
    require(releases==std::array<int,2>{4,2},
            "overlapping casts by one pilot and simultaneous enemies have separate fuse budgets");
}

void interrupt_armed_carrier() {
    m2::Loadout loaded, enemy;
    loaded.slots={M::PULSE_RIFLE,M::TRIG_IMPACT,M::RAIL_BEAM};
    enemy.slots={M::SHOTGUN_PELLET,M::DUAL_SALVO,M::SHOTGUN_PELLET};
    Arena fixture;
    m2::World world(fixture.map,{loaded,enemy},{{2000,5000},{3300,5000}});
    world.advance({m1::Action{0,0,1,1,0}});
    const auto& first=world.now().units[0];
    require(first.mode=="CAST_LOCK" && first.attn==58 && world.now().entities.empty(),
            "shooter pays whole impact beam group and stands still before spawning carrier");
    world.advance({m1::Action{},m1::Action{0,0,1,-1,0}});
    require(world.now().units[0].mode=="STAGGER" && world.now().units[0].rech_cd>0,
            "incoming fire interrupts an armed carrier in the normal world");
    for (int n=0;n<7;++n) {
        for (const auto& e:world.now().events)
            require(e.actor!=0 || (e.code!=1 && e.code!=9),"interrupted group spawned an orphan projectile or beam");
        world.advance({});
    }
}

void reflections_and_prisms() {
    auto bounce=plan({M::PULSE_RIFLE,M::RICOCHET_MOD});
    Arena a; a.vertical_wall(4500); a.step(&bounce); a.step();
    const auto* p=a.first(M::PULSE_RIFLE);
    require(p && p->vx==-1050 && p->age==2 && p->bounces_left==2 && p->dist_traveled==80,"reflect and reset only range");
    a.wait(2);
    require(a.hits.size()==1 && a.hits[0].e.target==0 && a.hits[0].e.imp==17,"full self-hit after three moves");
    Arena close; close.vertical_wall(3000); close.step(&bounce); close.wait(3);
    require(close.hits.empty(),"owner is safe while projectile age is below three");

    auto rocket=plan({M::BAZOOKA});
    Arena early; early.place(1,3300,5000); early.step(&rocket);
    require(early.hits.size()==1 && early.hits[0].e.target==1 && early.hits[0].e.imp==42,
            "age-zero explosion skips only its owner");
    Arena late; late.place(1,6000,5000); late.step(&rocket); late.wait(2);
    late.place(0,4600,5000); late.step();
    require(std::any_of(late.hits.begin(),late.hits.end(),[](const auto& h){
        return h.e.actor==0 && h.e.target==0 && h.e.dmg==10 && h.e.imp==42;
    }),"old rocket explosion applies its full damage and impact to its caster");

    auto impact=plan({M::PULSE_RIFLE,M::TRIG_IMPACT,M::MISSILE});
    Arena b; b.vertical_wall(4500); b.step(&impact); b.step();
    require(b.first(M::MISSILE) && b.first(M::MISSILE)->vx<0 && b.first(M::MISSILE)->age==0,
            "wall impact launches child along reflection");
    auto prism=plan({M::PRISM_WALL});
    Arena wall; wall.place(1,7000,5000); wall.step(&prism);
    require(wall.ranged.blocks_body({3500,6200},400) && !wall.ranged.blocks_body({3500,6900},400),
            "finite prism segment blocks a body");
    require(wall.event(13) && wall.event(13)->x==3500 && wall.event(13)->y==6250,"prism endpoint recorded");
    wall.step(nullptr,&bounce); wall.wait(3);
    p=wall.first(M::PULSE_RIFLE);
    require(p && p->vx>0 && p->bounces_left==2,"prism reflects rounds");
}

void beams_and_guidance() {
    auto beam=plan({M::RAIL_BEAM,M::PIERCE});
    auto rifle=plan({M::PULSE_RIFLE});
    Arena a(4);
    a.place(1,7000,5000); a.place(2,9500,5000); a.place(3,15000,5000);
    a.vertical_wall(11000); a.shields[1]=5;
    a.step(nullptr,&rifle); require(a.count(M::PULSE_RIFLE)==1,"intervening shot");
    a.step(&beam); require(a.hits.size()==2,"piercing ray crosses two units");
    require(a.hits[0].e.code==3 && a.hits[1].e.dmg==18 && a.count(M::PULSE_RIFLE)==0,"rail pierces guard and clears enemy shots");
    const auto* end=a.event(13);
    require(end && end->x==11000 && end->entity_id==a.event(1)->entity_id,"ray ends at real wall");
    require(a.recoils.empty(),"retired recoil is absent");
    Arena towers(4);
    towers.place(1,6500,5000); towers.place(2,8500,5000); towers.place(3,12000,5000);
    auto pod=plan({M::DRONE_POD});
    towers.advance({nullptr,&pod,&pod,nullptr});
    towers.place(1,6500,9500); towers.place(2,8500,9500);
    towers.step(&beam);
    require(towers.hits.size()==1 && towers.hits[0].e.target==3,"piercing ray can cross multiple enemy drone hulls");
    Arena c;
    auto guide=plan({M::MISSILE});
    c.place(1,25000,14500); c.step(&guide);
    const auto* first=c.first(M::MISSILE);
    require(first && first->vy>0 && first->vy<27,"missile guidance turns up to three degrees");
    c.wait(10); first=c.first(M::MISSILE);
    require(first && m2::ballistics::length({first->vx,first->vy})>=675,"missile accelerates toward 680");
}

void fields_and_deployables() {
    auto field=plan({M::GRAV_WELL});
    Arena a;
    a.place(1,4300,5000); a.shields[1]=5;
    a.step(&field); a.wait(2);
    require(a.hits.size()==1 && a.hits[0].e.target==1 && a.hits[0].e.imp==16 && a.hits[0].e.code==3,
            "well bypasses guard, damage once per body, owner grace");
    a.step();
    require(a.hits.size()==2 && a.hits[1].e.target==0,"well can damage its caster at age three");
    require(std::any_of(a.forces.begin(),a.forces.end(),[](const auto& f){return f.actor==0 && f.target==1 && f.displacement.x<0;}),
            "well pulls toward moving center");
    a.wait(36); require(!a.first(M::GRAV_WELL),"well expires after 40 steps");
    Arena pulled; pulled.place(1,4000,6500);
    pulled.s.units[1].aimx=1024;
    auto rifle=plan({M::PULSE_RIFLE});
    pulled.step(&field,&rifle);
    require(pulled.first(M::PULSE_RIFLE) && pulled.first(M::PULSE_RIFLE)->vy<0,"well bends a nearby small round");

    Arena mine;
    auto landmine=plan({M::PROX_MINE}); mine.step(&landmine); mine.wait(6);
    const auto* p=mine.first(M::PROX_MINE);
    require(p && p->vx==0 && p->x==4900 && p->dist_traveled==2500,"mine stops at exactly 2.5m");
    mine.place(1,6300,5000); mine.step();
    require(!mine.first(M::PROX_MINE) && mine.hits.size()==1 && mine.hits[0].e.imp==38,"hover proximity blast");
    Arena expired; expired.step(&landmine); expired.wait(55);
    require(expired.first(M::PROX_MINE),"mine remains for 49 full hover steps");
    expired.step(); require(!expired.first(M::PROX_MINE),"mine retires after fifty hover steps");

    auto pod=plan({M::DRONE_POD});
    Arena tower; tower.place(1,8000,5000); tower.step(&pod); tower.place(0,2000,10000); tower.wait(12);
    require(!tower.first(M::PULSE_RIFLE),"drone waits fourteen steps");
    tower.step();
    require(tower.first(M::PULSE_RIFLE) && !tower.first(M::PULSE_RIFLE)->flags,"pod fires fixed unmodified pulse");
    tower.wait(6); require(tower.hits.size()==1 && tower.hits[0].e.dmg==4 && tower.hits[0].e.imp==10,"drone pulse values");
    auto beam=plan({M::RAIL_BEAM});
    tower.step(nullptr,&beam); require(tower.first(M::DRONE_POD),"25 AP turret survives one rail");
    tower.step(nullptr,&beam); require(!tower.first(M::DRONE_POD),"turret can be destroyed");
    Arena far;
    far.place(1,13500,5000); far.step(&pod); far.place(0,2000,11000);
    for (int n=0;n<7;++n) far.step(nullptr,&rifle);
    far.wait(13);
    require(far.first(M::DRONE_POD),"seven beyond-maximum rifle contacts deal seven AP to the turret");
    far.place(1,7000,5000); far.step(nullptr,&beam);
    require(!far.first(M::DRONE_POD),"eighteen further damage removes its remaining eighteen AP");
}

void anchors_and_caps() {
    auto phase=plan({M::PHASE_ANCHOR});
    Arena a; a.step(&phase); a.wait(5); require(a.teleports.empty(),"live anchor until step seven");
    a.step(); require(a.teleports.size()==1 && a.teleports.front().x==7650 && a.s.entities.empty(),"phase travels 5250 from muzzle");
    auto fast=plan({M::PHASE_ANCHOR,M::HIGH_VEL});
    Arena b; b.step(&fast); b.wait(6);
    require(b.teleports.size()==1 && b.teleports[0].x==10009,"accelerated anchor covers seven bounded flight steps");
    Arena c; c.vertical_wall(6000); c.step(&phase); c.wait(6);
    require(c.teleports.size()==1 && c.teleports[0].x==5600,"phase landing clears body radius at wall");

    auto prism=plan({M::PRISM_WALL}), pod=plan({M::DRONE_POD}), cluster=plan({M::SHOTGUN_PELLET});
    Arena full(4);
    full.place(2,41000,2000); full.place(3,43000,14500);
    full.step(&pod); int original=full.first(M::DRONE_POD)->id; full.step(&pod);
    require(full.count(M::DRONE_POD)==1 && full.first(M::DRONE_POD)->id!=original,"new turret replaces previous turret");
    full.step(&prism); const int first_wall=full.first(M::PRISM_WALL)->id;
    full.step(&prism); full.step(&prism);
    require(full.count(M::PRISM_WALL)==2 && first_wall!=full.first(M::PRISM_WALL)->id,"two oldest-first prism slots");
    full.place(0,2000,11500);
    full.step(&cluster); const int oldest=full.first(M::SHOTGUN_PELLET)->id;
    for (int n=0;n<5;++n) full.step(&cluster,&cluster);
    require(full.count(M::PRISM_WALL)==2 && full.count(M::DRONE_POD)==1,"total cap preserves deployments before ordinary pellets");
    int seats[4]={}, last=-1;
    for (const auto& e:full.s.entities) {
        ++seats[e.owner]; require(e.id>last && e.id!=oldest,"strict ID order; oldest pellet retired"); last=e.id;
    }
    require(seats[0]==14 && seats[1]==14,"independent fourteen-entity pools");
    full.ranged.clear_projectiles([](const auto& e){return e.owner==1;});
    full.step();
    require(std::none_of(full.s.entities.begin(),full.s.entities.end(),[](const auto& e){return e.owner==1;}),
        "whip clearing removes runtime state as well as wire entries");
}

void os_rounds_and_structures() {
    auto rifle=plan({M::PULSE_RIFLE});
    auto reply=rifle; reply.first=-2;
    Arena a; a.shields[1]=2; a.place(1,4400,5000);
    a.step(&reply);
    require(a.primary_blocks==0 && a.hits.size()==1 && a.hits[0].e.source_id=="REPLY_PULSE",
            "fixed reply pulse cannot store another reply");
    a.step(&rifle);
    require(a.primary_blocks==1,"ordinary enemy root round can be parried");
    auto impact=plan({M::PULSE_RIFLE,M::TRIG_IMPACT,M::PULSE_RIFLE});
    Arena child; child.vertical_wall(4500); child.step(&impact); child.step();
    child.place(0,2000,9500); child.place(1,3000,5000);
    child.s.units[1].aimx=1024; child.prev=child.s; child.shields[1]=2; child.step();
    require(child.primary_blocks==0 && !child.hits.empty() && child.hits.back().e.code==5,"child projectile cannot prime parry");

    auto pod=plan({M::DRONE_POD});
    auto recon=pod; recon.first=-3;
    auto ray=plan({M::RAIL_BEAM,M::PIERCE});
    Arena tower;
    tower.place(1,8000,5000); tower.step(&pod); tower.place(0,4000,5000); tower.step(&recon);
    require(tower.s.entities.size()==2 && tower.s.entities.back().kind=="RECON_BEACON","radar and turret coexist");
    tower.place(0,2000,9000); tower.prev=tower.s; tower.step(nullptr,&ray);
    require(tower.s.entities.size()==1 && tower.first(M::DRONE_POD),"rail crosses and damages both structures of one owner");
    Arena lifetime;
    lifetime.step(&recon); lifetime.wait(58);
    require(lifetime.s.entities.size()==1 && lifetime.s.entities[0].kind=="RECON_BEACON","radar survives 59 ticks");
    lifetime.step(); require(lifetime.s.entities.size()==1 && lifetime.s.entities[0].age==60,"final radar report");
    lifetime.step(); require(lifetime.s.entities.empty(),"radar retires immediately after report six");
}

} // namespace

int main() {
    try {
        distance_and_mods(); fuses_and_shields(); interrupt_armed_carrier(); reflections_and_prisms();
        beams_and_guidance(); fields_and_deployables(); anchors_and_caps(); os_rounds_and_structures();
        std::cout<<"M2 ranged: modifiers, sweeps, fuses, fields, self-hit, deployables & caps passed\n";
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
