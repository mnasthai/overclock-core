#pragma once

#include <algorithm>
#include <array>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

// Immutable match equipment and the integer fire-control compiler.
namespace m2 {

enum class Frame { STD_FRAME, LIGHT_FRAME, HEAVY_FRAME };
enum class Booster { STD_BOOSTER, QUICK_BOOSTER, ASSAULT_BOOSTER };
enum class Chip { BALANCED_CHIP, CQC_CHIP, NEURAL_CHIP };
enum class Melee { PULSE_BLADE, PILE_BUNKER, LASER_WHIP };
enum class Os {
    NONE, DIRECT_BOOST, BLIND_OVERDRIVE, ASSAULT_ARMOR, BUCKLER_EX,
    KV_COMPRESS, VAMP_SIPHON, OVERCHARGE_CORE, EMERGENCY_COOL,
    FIRE_CONTROL, CIRCUIT_BREAKER, RETURN_BEACON, PARRY_REPLY, RECON_BEACON
};
enum class Module {
    EMPTY, PULSE_RIFLE, SHOTGUN_PELLET, BAZOOKA, RAIL_BEAM, MISSILE,
    PROX_MINE, GRAV_WELL, DRONE_POD, PHASE_ANCHOR,
    RICOCHET_MOD, HOMING, PIERCE, HIGH_IMPACT, HIGH_VEL, THRUSTER_KICK, JAMMER, EMP_SLOW,
    TRIG_IMPACT, TRIG_TIMER, TRIG_TRAIL, DUAL_SALVO, TRIPLE_SALVO, PRISM_WALL, OVERCLOCK
};

enum Flag {
    F_RICOCHET = 1, F_HOMING = 2, F_HIGH_IMPACT = 4, F_JAMMER = 8,
    F_TRIGGER = 16, F_OVERCLOCK = 32, F_EMP_SLOW = 64, F_PIERCE = 128
};

struct PayloadStats {
    int damage=0, impact=0, speed=0, ideal=0, range=0, windup=0;
};
enum class Role { empty, carrier, payload, modifier, trigger, salvo, retired };
struct ModuleInfo {
    std::string_view id;
    Role role;
    int cost;
    PayloadStats payload{};
};

// For independent-range payloads ideal is zero. Range is in mm; zero means
// lifetime or field geometry determines removal. Missile speed is its launch speed.
inline constexpr std::array<ModuleInfo,25> modules{{
    {"EMPTY",          Role::empty,     0},
    {"PULSE_RIFLE",    Role::carrier,   6, {4,12,1050,6000,9000,0}},
    {"SHOTGUN_PELLET", Role::carrier,  14, {3,10,950,3500,5500,0}},
    {"BAZOOKA",        Role::carrier,  18, {10,42,520,0,14000,3}},
    {"RAIL_BEAM",      Role::payload,  26, {18,36,0,0,14000,4}},
    {"MISSILE",        Role::carrier,  12, {6,20,480,0,13000,0}},
    {"PROX_MINE",      Role::carrier,  14, {8,38,380,0,2500,0}},
    {"GRAV_WELL",      Role::carrier,  20, {2,16,320,0,0,3}},
    {"DRONE_POD",      Role::payload,  24, {0,0,0,0,7000,0}},
    {"PHASE_ANCHOR",   Role::carrier,  18, {0,0,750,0,8000,0}},
    {"RICOCHET_MOD",   Role::modifier,  5},
    {"HOMING",         Role::retired,   8},
    {"PIERCE",         Role::modifier,  8},
    {"HIGH_IMPACT",    Role::modifier, 10},
    {"HIGH_VEL",       Role::modifier,  6},
    {"THRUSTER_KICK",  Role::retired,   4},
    {"JAMMER",         Role::retired,  10},
    {"EMP_SLOW",       Role::retired,   8},
    {"TRIG_IMPACT",    Role::trigger,  10},
    {"TRIG_TIMER",     Role::trigger,   8},
    {"TRIG_TRAIL",     Role::trigger,  12},
    {"DUAL_SALVO",     Role::salvo,     8},
    {"TRIPLE_SALVO",   Role::retired,  15},
    {"PRISM_WALL",     Role::payload,  14},
    {"OVERCLOCK",      Role::retired,   0}
}};
inline constexpr std::array<std::string_view,3> frame_ids{"STD_FRAME","LIGHT_FRAME","HEAVY_FRAME"};
inline constexpr std::array<std::string_view,3> booster_ids{"STD_BOOSTER","QUICK_BOOSTER","ASSAULT_BOOSTER"};
inline constexpr std::array<std::string_view,3> chip_ids{"BALANCED_CHIP","CQC_CHIP","NEURAL_CHIP"};
inline constexpr std::array<std::string_view,3> melee_ids{"PULSE_BLADE","PILE_BUNKER","LASER_WHIP"};
inline constexpr std::array<std::string_view,14> os_ids{
    "NONE","DIRECT_BOOST","BLIND_OVERDRIVE","ASSAULT_ARMOR","BUCKLER_EX",
    "KV_COMPRESS","VAMP_SIPHON","OVERCHARGE_CORE","EMERGENCY_COOL",
    "FIRE_CONTROL","CIRCUIT_BREAKER","RETURN_BEACON","PARRY_REPLY","RECON_BEACON"
};
inline bool is_core_os(Os firmware) { return firmware>=Os::FIRE_CONTROL; }
inline std::string_view name(Frame value)   { return frame_ids.at(static_cast<size_t>(value)); }
inline std::string_view name(Booster value) { return booster_ids.at(static_cast<size_t>(value)); }
inline std::string_view name(Chip value)    { return chip_ids.at(static_cast<size_t>(value)); }
inline std::string_view name(Melee value)   { return melee_ids.at(static_cast<size_t>(value)); }
inline std::string_view name(Os value)      { return os_ids.at(static_cast<size_t>(value)); }
inline std::string_view name(Module value)  { return modules.at(static_cast<size_t>(value)).id; }
inline constexpr const PayloadStats& payload_stats(Module value) {
    return modules[static_cast<size_t>(value)].payload;
}
struct FireOptions {
    std::array<bool,8> allows{};
    bool dual_exclusive=false, no_fuse_child=false, trail_repeat=false;
};
inline constexpr auto fire_options=[] {
    std::array<FireOptions,modules.size()> table{};
#define FIRE_OPTIONS(id, ...) table[static_cast<size_t>(Module::id)].allows={__VA_ARGS__};
#define DUAL_EXCLUSIVE(id) table[static_cast<size_t>(Module::id)].dual_exclusive=true;
#define NO_FUSE_CHILD(id) table[static_cast<size_t>(Module::id)].no_fuse_child=true;
#define TRAIL_REPEAT(id) table[static_cast<size_t>(Module::id)].trail_repeat=true;
#include "m2_fire_catalog.inc"
#undef FIRE_OPTIONS
#undef DUAL_EXCLUSIVE
#undef NO_FUSE_CHILD
#undef TRAIL_REPEAT
    return table;
}();
inline constexpr std::array<Module,8> plugins{Module::HIGH_VEL,Module::HIGH_IMPACT,Module::RICOCHET_MOD,
    Module::PIERCE,Module::DUAL_SALVO,Module::TRIG_IMPACT,Module::TRIG_TIMER,Module::TRIG_TRAIL};
inline bool payload(Module module) {
    auto role=modules.at(static_cast<size_t>(module)).role;
    return role==Role::payload || role==Role::carrier;
}

// The preseason grant contains one rifle. The three-rifle M1 fixture is a
// separate archived ruleset. A match may also supply a validated final loadout.
struct Loadout {
    Frame frame=Frame::STD_FRAME;
    Booster booster=Booster::STD_BOOSTER;
    Chip chip=Chip::BALANCED_CHIP;
    Melee melee=Melee::PULSE_BLADE;
    std::array<Os,2> os{Os::NONE, Os::NONE};
    int cap=3;
    std::array<Module,6> slots{Module::PULSE_RIFLE};
};
inline bool has(const Loadout& kit, Os firmware) {
    return kit.os[0]==firmware || kit.os[1]==firmware;
}
inline int group_end(const Loadout& kit,int pc) {
    const Module first=kit.slots[pc++];
    if (!payload(first)) throw std::invalid_argument("fire group must begin with a payload");
    if (pc==kit.cap || kit.slots[pc]==Module::EMPTY || payload(kit.slots[pc])) return pc;
    const Module plug=kit.slots[pc++];
    const auto where=std::find(plugins.begin(),plugins.end(),plug);
    const auto& options=fire_options[static_cast<size_t>(first)];
    if (where==plugins.end() || !options.allows[where-plugins.begin()])
        throw std::invalid_argument("incompatible fire group: "+std::string(name(first))+" + "+std::string(name(plug)));
    const auto role=modules[static_cast<size_t>(plug)].role;
    if (role==Role::modifier) return pc;
    if (pc==kit.cap || !payload(kit.slots[pc])) throw std::invalid_argument("fire group requires second payload");
    const Module second=kit.slots[pc++];
    if ((role==Role::trigger && fire_options[static_cast<size_t>(second)].no_fuse_child) ||
        (role==Role::salvo && second==first && options.dual_exclusive))
        throw std::invalid_argument("incompatible second payload: "+std::string(name(second)));
    return pc;
}
inline int group_start_mask(const Loadout& kit) {
    int mask=0;
    for (int pc=0;pc<kit.cap;) {
        if (kit.slots[pc]==Module::EMPTY) { ++pc; continue; }
        mask|=1<<pc;
        pc=group_end(kit,pc);
    }
    return mask;
}
inline void validate(const Loadout& kit) {
    if (static_cast<size_t>(kit.frame)>=frame_ids.size() || static_cast<size_t>(kit.booster)>=booster_ids.size() ||
        static_cast<size_t>(kit.chip)>=chip_ids.size() || static_cast<size_t>(kit.melee)>=melee_ids.size() ||
        static_cast<size_t>(kit.os[0])>=os_ids.size() || static_cast<size_t>(kit.os[1])>=os_ids.size())
        throw std::invalid_argument("unknown equipment ID");
    if (kit.os[0]!=Os::NONE && kit.os[1]!=Os::NONE && is_core_os(kit.os[0])==is_core_os(kit.os[1]))
        throw std::invalid_argument("choose at most one core OS and one passive firmware");
    if (kit.cap<3 || kit.cap>6) throw std::invalid_argument("capacity must be 3 through 6");
    const int usable=has(kit,Os::KV_COMPRESS) ? std::min(kit.cap,5) : kit.cap;
    for (int i=0; i<6; ++i) {
        if (static_cast<size_t>(kit.slots[i])>=modules.size()) throw std::invalid_argument("unknown module ID");
        if (i>=usable && kit.slots[i]!=Module::EMPTY)
            throw std::invalid_argument("module outside usable capacity");
    }
    group_start_mask(kit);
}

template<class Enum, size_t N>
inline Enum equipment_id(const std::array<std::string_view,N>& ids, std::string_view token) {
    const auto found=std::find(ids.begin(),ids.end(),token);
    if (found==ids.end()) throw std::invalid_argument("unknown equipment ID: "+std::string(token));
    return static_cast<Enum>(found-ids.begin());
}
inline Module module_id(std::string_view token) {
    const auto found=std::find_if(modules.begin(),modules.end(),[token](const ModuleInfo& i){return i.id==token;});
    if (found==modules.end()) throw std::invalid_argument("unknown module ID: "+std::string(token));
    return static_cast<Module>(found-modules.begin());
}
inline Loadout parse_loadout(std::string_view line,int expected_seat) {
    std::istringstream in{std::string(line)};
    auto token=[&]() {
        std::string result;
        if (!(in>>result)) throw std::invalid_argument("incomplete LOADOUT");
        return result;
    };
    if (expected_seat<0 || expected_seat>3 || token()!="LOADOUT" || token()!=std::to_string(expected_seat))
        throw std::invalid_argument("invalid LOADOUT seat");
    Loadout kit;
    kit.frame=equipment_id<Frame>(frame_ids,token());
    kit.booster=equipment_id<Booster>(booster_ids,token());
    kit.chip=equipment_id<Chip>(chip_ids,token());
    kit.melee=equipment_id<Melee>(melee_ids,token());
    for (auto& os : kit.os) os=equipment_id<Os>(os_ids,token());
    const auto cap=token();
    if (cap.size()!=1 || cap.front()<'3' || cap.front()>'6') throw std::invalid_argument("invalid LOADOUT cap");
    kit.cap=cap.front()-'0';
    for (int i=0; i<kit.cap; ++i) kit.slots[i]=module_id(token());
    std::string extra;
    if (in>>extra) throw std::invalid_argument("trailing LOADOUT fields");
    validate(kit);
    return kit;
}
inline std::string loadout_line(const Loadout& kit,int seat) {
    validate(kit);
    if (seat<0 || seat>3) throw std::invalid_argument("invalid LOADOUT seat");
    std::ostringstream out;
    out<<"LOADOUT "<<seat<<' '<<name(kit.frame)<<' '<<name(kit.booster)<<' '<<name(kit.chip)
       <<' '<<name(kit.melee)<<' '<<name(kit.os[0])<<' '<<name(kit.os[1])<<' '<<kit.cap;
    for (int i=0; i<kit.cap; ++i) out<<' '<<name(kit.slots[i]);
    return out.str();
}

struct Mods {
    int flags=0, high_impact=0, high_vel=0;
    bool kick=false;
};
struct Shot {
    Module module=Module::EMPTY, trigger=Module::EMPTY;
    int parent=-1, angle=0;
    Mods mods{};
};
inline constexpr int pellet_count(Module value) { return value==Module::SHOTGUN_PELLET ? 3 : 1; }
inline constexpr int impact_bonus(const Shot& item) {
    return 18*item.mods.high_impact/pellet_count(item.module);
}
inline constexpr int jammer_drain(const Shot& item) {
    return (item.mods.flags & F_JAMMER) ? 15/pellet_count(item.module) : 0;
}
inline constexpr int bounce_bonus(const Shot& item) {
    return (item.mods.flags & F_RICOCHET) ? 5/pellet_count(item.module) : 0;
}
struct CastPlan {
    int first=-1, next_pc=0, cost=0, windup=0, interval=0, count=0;
    int discount=0;
    bool fizzled=false, recharge=false, overclock=false;
    std::array<Shot,6> shots{};
};
inline int trigger_releases(Module carrier,Module plug,Module child) {
    if (plug!=Module::TRIG_TRAIL || !fire_options[static_cast<size_t>(child)].trail_repeat) return 1;
    // A phase anchor retires on step seven, before the second trail pulse.
    return carrier==Module::PHASE_ANCHOR ? 1 : 2;
}

inline CastPlan compile_cast(const Loadout& kit,int pc) {
    validate(kit);
    if (pc<0 || pc>kit.cap) throw std::invalid_argument("pc outside pipeline");
    CastPlan plan;
    const int starts=group_start_mask(kit);
    while (pc<kit.cap && kit.slots[pc]==Module::EMPTY) ++pc;
    if (!(starts&(1<<pc))) return plan;
    plan.first=pc;
    const auto base=kit.slots[pc];
    const int end=group_end(kit,pc);
    const Module plug=pc+1<end ? kit.slots[pc+1] : Module::EMPTY;
    auto& root=plan.shots[0];
    root.module=base;
    plan.count=1;
    plan.windup=payload_stats(base).windup;
    plan.cost=modules[static_cast<size_t>(base)].cost+modules[static_cast<size_t>(plug)].cost;
    switch (plug) {
        case Module::HIGH_VEL: root.mods.high_vel=1; break;
        case Module::HIGH_IMPACT: root.mods.high_impact=1; root.mods.flags|=F_HIGH_IMPACT; break;
        case Module::RICOCHET_MOD: root.mods.flags|=F_RICOCHET; break;
        case Module::PIERCE: root.mods.flags|=F_PIERCE; break;
        default: break;
    }
    if (end-pc==3) {
        auto& second=plan.shots[1];
        second.module=kit.slots[pc+2];
        plan.count=2;
        plan.windup=std::max(plan.windup,payload_stats(second.module).windup);
        plan.cost+=modules[static_cast<size_t>(second.module)].cost*trigger_releases(base,plug,second.module);
        if (plug==Module::DUAL_SALVO) {
            root.angle=-14;
            second.angle=14;
        } else {
            root.mods.flags|=F_TRIGGER;
            root.trigger=plug;
            second.parent=0;
        }
    }
    if (has(kit,Os::KV_COMPRESS)) {
        plan.discount=plan.cost*15/100;
        plan.cost-=plan.discount;
    }
    pc=end;
    while (pc<kit.cap && kit.slots[pc]==Module::EMPTY) ++pc;
    plan.recharge=pc==kit.cap;
    plan.next_pc=plan.recharge ? 0 : pc;
    plan.interval=plan.recharge ? (has(kit,Os::KV_COMPRESS) ? 17 : 18) : 4;
    return plan;
}

// Ready-to-run lab opponents. Each group follows the same grammar as submissions.
inline Loadout preset(std::string_view id) {
    using M=Module;
    Loadout kit;
    if (id=="sparring") return kit;
    if (id=="starter") {
        kit.frame=Frame::LIGHT_FRAME;
        kit.booster=Booster::QUICK_BOOSTER;
        kit.chip=Chip::CQC_CHIP;
        return kit;
    }
    kit.frame=Frame::HEAVY_FRAME;
    kit.booster=Booster::QUICK_BOOSTER;
    kit.chip=Chip::NEURAL_CHIP;
    kit.cap=4;
    if (id=="pile") {
        kit.frame=Frame::LIGHT_FRAME;
        kit.booster=Booster::ASSAULT_BOOSTER;
        kit.chip=Chip::CQC_CHIP;
        kit.melee=Melee::PILE_BUNKER;
        kit.os[0]=Os::DIRECT_BOOST;
        kit.slots={M::PHASE_ANCHOR,M::SHOTGUN_PELLET,M::HIGH_IMPACT,M::SHOTGUN_PELLET};
    } else if (id=="ricochet") {
        kit.booster=Booster::QUICK_BOOSTER;
        kit.os[0]=Os::KV_COMPRESS;
        kit.slots={M::PULSE_RIFLE,M::RICOCHET_MOD,M::MISSILE,M::HIGH_VEL};
    } else if (id=="breach") {
        kit.chip=Chip::CQC_CHIP;
        kit.os[0]=Os::BLIND_OVERDRIVE;
        kit.slots={M::PULSE_RIFLE,M::TRIG_IMPACT,M::BAZOOKA,M::PULSE_RIFLE};
    } else if (id=="gravity" || id=="missile_well") {
        kit.frame=Frame::LIGHT_FRAME;
        kit.booster=Booster::QUICK_BOOSTER;
        kit.chip=Chip::NEURAL_CHIP;
        kit.melee=Melee::LASER_WHIP;
        kit.os[0]=Os::ASSAULT_ARMOR;
        if (id=="gravity") {
            kit.slots={M::GRAV_WELL,M::TRIG_TIMER,M::SHOTGUN_PELLET,M::PULSE_RIFLE};
        } else {
            kit.cap=5;
            kit.slots={M::MISSILE,M::TRIG_TIMER,M::GRAV_WELL,M::MISSILE,M::HIGH_VEL};
        }
    } else if (id=="rail") {
        kit.frame=Frame::HEAVY_FRAME;
        kit.chip=Chip::NEURAL_CHIP;
        kit.melee=Melee::LASER_WHIP;
        kit.os[0]=Os::OVERCHARGE_CORE;
        kit.cap=3;
        kit.slots={M::RAIL_BEAM,M::PIERCE,M::PRISM_WALL};
    } else if (id=="trail") {
        kit.booster=Booster::ASSAULT_BOOSTER;
        kit.os[0]=Os::VAMP_SIPHON;
        kit.slots={M::MISSILE,M::TRIG_TRAIL,M::PROX_MINE,M::DRONE_POD};
    } else {
        throw std::invalid_argument("unknown M2 preset: "+std::string(id));
    }
    return kit;
}

} // namespace m2
