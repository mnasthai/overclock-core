#include "../core/m2_vm.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <set>

namespace {
using namespace m2;
using M=Module;

void check(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
template<class Operation>
void rejected(Operation operation,const char* message) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}
Loadout pipeline(std::initializer_list<M> slots) {
    Loadout kit;
    kit.cap=std::max(3,int(slots.size()));
    kit.slots.fill(M::EMPTY);
    std::copy(slots.begin(),slots.end(),kit.slots.begin());
    return kit;
}

void catalog_and_loadouts() {
    int active=0;
    for (const auto& m:modules) {
        check(name(module_id(m.id))==m.id,"catalog round trip");
        if (m.role!=Role::empty && m.role!=Role::retired) ++active;
    }
    check(active==18,"ten payloads and eight plugins");
    auto starter=preset("starter");
    check(starter.frame==Frame::LIGHT_FRAME && starter.booster==Booster::QUICK_BOOSTER && starter.chip==Chip::CQC_CHIP,"starter grant");
    auto sparring=preset("sparring");
    check(sparring.frame==Frame::STD_FRAME && sparring.booster==Booster::STD_BOOSTER && sparring.chip==Chip::BALANCED_CHIP,"sparring hardware");
    for (auto id:{"starter","sparring","pile","ricochet","gravity","missile_well","breach","rail","trail"}) {
        auto kit=preset(id);
        const auto line=loadout_line(kit,2);
        check(loadout_line(parse_loadout(line,2),2)==line,"official preset wire round trip");
        rejected([&] { parse_loadout(line,0); },"wrong seat");
        rejected([&] { parse_loadout(line+" EMPTY",2); },"excess slot");
    }
    auto bad=starter;
    bad.slots[4]=M::MISSILE;
    rejected([&] { validate(bad); },"module outside capacity");
    for (auto retired:{M::JAMMER,M::EMP_SLOW,M::THRUSTER_KICK,M::HOMING,M::OVERCLOCK,M::TRIPLE_SALVO})
        rejected([&] { validate(pipeline({M::PULSE_RIFLE,retired})); },"retired plugin accepted");
}

void grammar_and_costs() {
    const auto mixed=pipeline({M::SHOTGUN_PELLET,M::RICOCHET_MOD,M::MISSILE,M::TRIG_TRAIL,M::PROX_MINE});
    check(group_start_mask(mixed)==5,"two complete groups");
    const auto group=compile_cast(mixed,0), trail=compile_cast(mixed,2);
    check(group.next_pc==2 && group.interval==4 && group.cost==19 && group.shots[0].mods.flags==F_RICOCHET,"first group");
    check(trail.recharge && trail.interval==18 && trail.cost==52 && trail.count==2,"reserve both trail mines");
    check(compile_cast(mixed,1).count==0 && compile_cast(mixed,4).count==0,"subslots cannot start casts");
    const auto laser=compile_cast(pipeline({M::PULSE_RIFLE,M::TRIG_IMPACT,M::RAIL_BEAM}),0);
    check(laser.windup==4 && laser.cost==42 && laser.shots[1].parent==0 && laser.shots[1].mods.flags==0,
          "carrier prepays for unmodified charged beam");
    const auto heavy=compile_cast(pipeline({M::SHOTGUN_PELLET,M::TRIG_TRAIL,M::BAZOOKA}),0);
    check(heavy.windup==3 && heavy.cost==44,"shotgun trail pays for exactly one heavy release");
    const auto early=compile_cast(pipeline({M::PHASE_ANCHOR,M::TRIG_TRAIL,M::PROX_MINE}),0);
    check(early.cost==44,"short-lived anchor has only one trail opportunity");
    auto dual=pipeline({M::RAIL_BEAM,M::DUAL_SALVO,M::PULSE_RIFLE});
    dual.os[0]=Os::KV_COMPRESS;
    const auto two=compile_cast(dual,0);
    check(two.windup==4 && two.interval==17 && two.cost==34 && two.discount==6 && two.shots[0].angle==-14 &&
          two.shots[1].angle==14 && two.shots[1].parent==-1,"discounted independent dual salvo");
    auto single=pipeline({M::PULSE_RIFLE});
    single.os[0]=Os::KV_COMPRESS;
    check(compile_cast(single,0).cost==6 && compile_cast(single,0).discount==0,"round savings down");
    auto compressed_trail=mixed;
    compressed_trail.os[0]=Os::KV_COMPRESS;
    const auto prepaid=compile_cast(compressed_trail,2);
    check(prepaid.cost==45 && prepaid.discount==7 && prepaid.interval==17,
          "discount applies to the whole group after reserving every trigger payload");
    const auto leading=pipeline({M::EMPTY,M::PULSE_RIFLE,M::EMPTY,M::DRONE_POD,M::EMPTY});
    check(compile_cast(leading,0).first==1 && compile_cast(leading,0).next_pc==3 &&
          compile_cast(leading,3).recharge,"skip empty slots");
    check(!compile_cast(pipeline({}),0).count,"all-empty pipeline");

    for (auto bad:{pipeline({M::HIGH_VEL,M::MISSILE}),pipeline({M::MISSILE,M::HIGH_VEL,M::HIGH_IMPACT}),
                  pipeline({M::PULSE_RIFLE,M::TRIG_TIMER}),pipeline({M::MISSILE,M::TRIG_TIMER,M::EMPTY,M::PULSE_RIFLE}),
                  pipeline({M::PULSE_RIFLE,M::TRIG_TIMER,M::RAIL_BEAM,M::HIGH_IMPACT}),
                  pipeline({M::RAIL_BEAM,M::TRIG_IMPACT,M::PULSE_RIFLE}),pipeline({M::DRONE_POD,M::HIGH_IMPACT}),
                  pipeline({M::PHASE_ANCHOR,M::TRIG_TIMER,M::MISSILE}),pipeline({M::PROX_MINE,M::PIERCE}),
                  pipeline({M::PULSE_RIFLE,M::TRIG_TRAIL,M::PHASE_ANCHOR}),pipeline({M::DRONE_POD,M::DUAL_SALVO,M::DRONE_POD})})
        rejected([&] { validate(bad); },"illegal group accepted");
    auto slot6=pipeline({M::PULSE_RIFLE,M::PULSE_RIFLE,M::PULSE_RIFLE,M::PULSE_RIFLE,M::PULSE_RIFLE,M::PULSE_RIFLE});
    slot6.os[0]=Os::KV_COMPRESS;
    rejected([&] { validate(slot6); },"KV sixth slot");
}

void matrix() {
    for (const auto& carrier:modules) for (auto plug:plugins) for (const auto& second:modules) {
        const Module a=module_id(carrier.id), b=module_id(second.id);
        if (!payload(a) || !payload(b)) continue;
        const auto role=modules[static_cast<size_t>(plug)].role;
        Loadout kit=role==Role::modifier ? pipeline({a,plug}) : pipeline({a,plug,b});
        const auto& options=fire_options[static_cast<size_t>(a)];
        const int col=int(std::find(plugins.begin(),plugins.end(),plug)-plugins.begin());
        const bool legal=options.allows[col] && !(role==Role::trigger && fire_options[static_cast<size_t>(b)].no_fuse_child) &&
                         !(role==Role::salvo && a==b && options.dual_exclusive);
        if (!legal) {
            rejected([&] { compile_cast(kit,0); },"invalid matrix entry");
            continue;
        }
        auto plan=compile_cast(kit,0);
        check(plan.count==(role==Role::modifier ? 1 : 2) && plan.recharge &&
              plan.windup>=payload_stats(a).windup && (plan.count==1 || plan.windup>=payload_stats(b).windup),
              "group windup includes all payloads");
    }
}
}

int main() {
    try {
        catalog_and_loadouts();
        grammar_and_costs();
        matrix();
        std::cout<<"M2 VM: catalog, wire loadouts, full compatibility matrix, pricing and group timing OK\n";
    } catch (const std::exception& error) {
        std::cerr<<"M2 VM: "<<error.what()<<'\n';
        return 1;
    }
}
