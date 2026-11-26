#include "../core/m2_engine.hpp"
#include <iostream>

namespace {
using namespace m2;
using m1::Action;
using m1::Vec;
using M=Module;

void check(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
m1::Map flat() {
    m1::Map map;
    map.id="unit_fixture"; map.grid.assign(36,std::string(56,'.')); map.waves=map.grid;
    return map;
}
Loadout kit(std::initializer_list<M> slots) {
    Loadout result;
    result.cap=std::max(3,int(slots.size())); result.slots.fill(M::EMPTY);
    std::copy(slots.begin(),slots.end(),result.slots.begin());
    return result;
}
World duel(const Loadout& a,const Loadout& b,int enemy_x=3400,m1::Config cfg=match_config()) {
    return World(flat(),{a,b},{{2000,5000},{enemy_x,5000}},cfg);
}
constexpr Action fire{0,0,1,1,0}, return_fire{0,0,1,-1,0}, blade{0,0,2,1,0};
constexpr Action qb{0,0,3,1,0}, guard{0,0,4,-1,0};
void play(World& w,Action a={},Action b={}) { w.advance({a,b,{},{}}); }
void until(World& w,int t) {
    while (!w.done && w.now().t<t) play(w);
    check(w.now().t==t,"unexpected early terminal");
}
const m1::Event* event(const World& w,int code,int actor=-2,int target=-2,std::string_view source={}) {
    for (const auto& e:w.now().events) {
        if (e.code==code && (actor==-2 || e.actor==actor) && (target==-2 || e.target==target) &&
            (source.empty() || e.source_id==source)) return &e;
    }
    return nullptr;
}

constexpr Action core{0,0,5,1,0}, core_back{0,0,5,-1,0};
Loadout firmware(Os os) {
    Loadout value; value.os[0]=os; return value;
}
void hardware_and_clocks() {
    auto light=Loadout{}, heavy=firmware(Os::ASSAULT_ARMOR);
    light.frame=Frame::LIGHT_FRAME; light.booster=Booster::QUICK_BOOSTER;
    heavy.frame=Frame::HEAVY_FRAME; heavy.booster=Booster::ASSAULT_BOOSTER;
    auto custom=match_config(); custom.max_ap=121;
    auto scaled=duel(light,heavy,14000,custom);
    check(scaled.now().units[0].ap==96 && scaled.now().units[1].ap==141,
          "frame AP scales with the configured base before the flat armor cost");
    auto w=duel(light,heavy,14000);
    check(w.max_ap(0)==160 && w.max_ap(1)==240,"frame and assault armor AP");
    play(w,{0,1,1,1,0},{0,1,0,0,0});
    check(w.now().units[0].vy==440 && w.now().units[1].vy==110 && w.now().units[0].attn==97,
          "light frame and heavy acceleration");
    play(w,qb,qb);
    check(w.now().units[0].qb_cd==15 && w.now().units[1].qb_cd==17 &&
          w.now().units[0].attn==89 && w.now().units[1].attn==84,"booster cost and clock");
    play(w); check(w.now().units[0].vx==550 && w.now().units[1].vx==0,"different booster startup");
    play(w); check(w.now().units[0].vx==550 && w.now().units[1].vx==800,"boost travel");
    auto compressed=kit({M::PULSE_RIFLE,M::HIGH_IMPACT}); compressed.os[0]=Os::KV_COMPRESS;
    auto cache=duel(compressed,Loadout{},14000);
    play(cache,fire);
    check(cache.now().units[0].attn==89 && cache.now().units[0].rech_cd==16,"KV cost 14 and recharge 17");
}
void scheduling_and_cancel() {
    auto schedule=kit({M::EMPTY,M::PULSE_RIFLE,M::RAIL_BEAM}); schedule.os[0]=Os::FIRE_CONTROL;
    auto w=duel(schedule,Loadout{},14000);
    check(w.now().units[0].group_mask==6 && w.now().units[0].pc==1,"group mask excludes empty slots");
    play(w,{0,0,12,1,0});
    const auto* dispatched=event(w,14,0,-2,"FIRE_CONTROL");
    check(dispatched && dispatched->aux==4 && dispatched->flags==2 && w.now().units[0].attn==70 &&
          w.now().units[0].group_mask==2 && w.now().units[0].mode=="CAST_LOCK","select later group at an extra cost");
    until(w,4); play(w);
    check(event(w,1,0,-2,"RAIL_BEAM"),"rail releases after four ticks");
    until(w,8); play(w,{0,0,12,1,0});
    check(!event(w,1) && w.now().units[0].pc==1,"used group cannot be reused");
    play(w,fire); check(w.now().units[0].rech_cd==17 && event(w,1,0,-2,"PULSE_RIFLE"),"exhaustion pays recharge");
    auto reload=duel(schedule,Loadout{},18000);
    play(reload,core);
    check(!event(reload,14,0,-2,"FIRE_RELOAD") && reload.now().units[0].rech_cd==0,"unused circuit cannot reload");
    play(reload,{0,0,11,1,0});
    check(reload.now().units[0].attn==97 && !event(reload,14,0,-2,"FIRE_CONTROL"),
          "explicit in-order group pays its ordinary cost");
    play(reload,core);
    check(!event(reload,14,0,-2,"FIRE_RELOAD") && reload.now().units[0].group_mask==4,"reload does not bypass cast interval");
    until(reload,5); play(reload,core);
    const auto* reloaded=event(reload,14,0,-2,"FIRE_RELOAD");
    check(reloaded && reloaded->aux==18 && reloaded->flags==4 && reload.now().units[0].group_mask==6 &&
          reload.now().units[0].rech_cd==17,"reload discards unfired groups and pays the full cycle");
    until(reload,22); play(reload,fire);
    check(!event(reload,1,0),"cannot fire one step before reload completes");
    play(reload,fire); check(event(reload,1,0,-2,"PULSE_RIFLE"),"ordinary group fires after recharge");
    schedule.os[1]=Os::KV_COMPRESS;
    auto compressed=duel(schedule,Loadout{},18000);
    play(compressed,{0,0,12,1,0});
    const auto* discount=event(compressed,14,0,-2,"KV_COMPRESS");
    check(discount && discount->aux==3 && compressed.now().units[0].attn==73,"KV discounts the group before the surcharge");
    until(compressed,8); play(compressed,core);
    check(compressed.now().units[0].rech_cd==16,"KV active reload pays its full seventeen-step cycle");
    m1::Config exact=match_config(); exact.max_attn=39;
    schedule.os[1]=Os::NONE;
    auto starved=duel(schedule,Loadout{},18000,exact);
    play(starved,{0,0,12,1,0});
    check(starved.now().units[0].group_mask==6 && starved.now().units[0].attn==39 && !event(starved,14,0),
          "surcharge must be affordable before consuming a group");
    auto stop=kit({M::PULSE_RIFLE,M::TRIG_IMPACT,M::RAIL_BEAM}); stop.os[0]=Os::CIRCUIT_BREAKER;
    auto canceled=duel(stop,Loadout{},14000);
    play(canceled,fire); const int paid=canceled.now().units[0].attn;
    play(canceled,core); check(canceled.now().units[0].break_left==2 && canceled.now().units[0].attn==paid &&
                              canceled.now().units[0].rech_cd==20 && canceled.now().units[0].core_cd==139,
                              "paid charge canceled without resetting a paid clock");
    play(canceled); check(canceled.now().units[0].mode=="FREE","two tick cancel recovery");
    play(canceled,blade); play(canceled,core);
    check(canceled.now().units[0].break_left==2 && canceled.now().units[0].mode=="MELEE","cannot cancel during breaker cooldown");
    until(canceled,22); play(canceled,fire); play(canceled,core);
    check(canceled.now().units[0].mode=="CAST_LOCK","breaker cooldown also applies to heavy casts");
    until(canceled,26); play(canceled,core);
    check(event(canceled,1,0,-2,"PULSE_RIFLE"),"release tick survives invalid cancel");
    for (int second:{141,281}) {
        until(canceled,second-1); play(canceled,blade); play(canceled,core);
        check(event(canceled,14,0,-2,"CIRCUIT_BREAKER"),"breaker becomes available exactly at 140 steps");
    }
    until(canceled,420); play(canceled,blade); play(canceled,core);
    check(canceled.now().units[0].break_left==0 && canceled.now().units[0].mode=="MELEE","fourth cancel rejected");
    auto late=duel(stop,Loadout{},14000); play(late,fire); until(late,4); play(late,core);
    check(late.now().units[0].break_left==3 && event(late,1),"release cannot also be canceled");
    m1::Config cfg; cfg.max_attn=40;
    auto low=duel(stop,Loadout{},14000,cfg); play(low,fire);
    check(low.now().units[0].rech_cd==0 && low.now().units[0].mode=="FREE","insufficient attention rejects group");
}
void beacons() {
    auto w=duel(firmware(Os::RETURN_BEACON),Loadout{},13000);
    play(w,core); check(w.now().units[0].beacon_t==30 && w.now().units[0].attn==92 &&
                        w.now().entities.back().kind=="RETURN_BEACON","public return marker and full cost");
    auto markers=duel(firmware(Os::RETURN_BEACON),firmware(Os::RETURN_BEACON),13000);
    play(markers,{},core); play(markers,core);
    check(markers.now().entities.size()==2 && markers.now().entities[0].id<markers.now().entities[1].id,
          "later marker from lower seat preserves replay entity ordering");
    for (int i=0;i<12;++i) play(w,{1,0,0,0,0});
    check(w.now().units[0].x>6000,"return starts more than four metres from its marker");
    const int before=w.now().units[0].attn;
    play(w,core);
    check(w.now().units[0].x==2000 && w.now().units[0].beacon_t==0 && w.now().units[0].attn==before &&
          w.now().units[0].core_cd>0 && w.now().entities.empty(),"position-only recall");
    auto beam=kit({M::RAIL_BEAM});
    auto broken=duel(firmware(Os::RETURN_BEACON),beam,13000);
    play(broken,core,return_fire);
    for (int i=0;i<3;++i) play(broken,{0,1,0,0,0});
    play(broken,core);
    const auto* destroyed_on_recall=event(broken,14,0,-2,"RETURN_RECALL");
    check(broken.now().entities.empty() && broken.now().units[0].beacon_t==0 && broken.now().units[0].y>5500 &&
          destroyed_on_recall && destroyed_on_recall->aux==0,"a laser can destroy the 15 AP marker on the return step");
    m1::Config low=match_config(); low.max_attn=30;
    auto heavy_impact=kit({M::PULSE_RIFLE,M::HIGH_IMPACT});
    auto interrupted=duel(firmware(Os::RETURN_BEACON),heavy_impact,3400,low);
    play(interrupted,core); play(interrupted,core,return_fire);
    const auto* failed_recall=event(interrupted,14,0,-2,"RETURN_RECALL");
    check(interrupted.now().units[0].mode=="STAGGER" && failed_recall && failed_recall->aux==0,
          "same-step attention breach interrupts a requested recall");
    auto far=duel(firmware(Os::RETURN_BEACON),Loadout{},18000);
    play(far,core); for (int i=0;i<14;++i) play(far,{1,0,0,0,0});
    const int outside=far.now().units[0].x; play(far,core);
    check(far.now().units[0].x==outside && far.now().units[0].beacon_t==0,"outside return radius consumes marker");
    auto crumble=flat(); crumble.waves[10][4]='0';
    m1::Config early; early.shrink_start=7;
    World collapse(crumble,{firmware(Os::RETURN_BEACON),{}},{{2000,5000},{13000,5000}},early);
    play(collapse,core); for (int i=0;i<6;++i) play(collapse,{1,0,0,0,0});
    play(collapse,core);
    const auto* rejected=event(collapse,14,0,-2,"RETURN_RECALL");
    check(rejected && rejected->aux==0 && collapse.now().units[0].alive,"collapse on return tick invalidates beacon");
    auto survey=firmware(Os::RECON_BEACON);
    auto map=flat(); map.grid[10][18]='"';
    World scan(map,{survey,{}, {},{}},{{4000,5000},{9000,5000},{4000,1900},{14000,5000}});
    play(scan,core); check(scan.now().entities.front().kind=="RECON_BEACON" && scan.now().units[0].attn==92 &&
                          scan.now().units[0].core_cd==99,
                          "separate visible recon entity");
    until(scan,10);
    check(scan.now().units[0].scan_t==10 && scan.now().units[0].scan==std::array<int,4>{1,1,0,0} &&
          !(scan.now().units[1].vis_mask&1),"scanner reports quadrant counts including fog");
    const auto& reports=scan.now().units[0].recon_contacts;
    check(reports[1].flags==13 && reports[1].pos.x==9000 && reports[2].flags<0 && reports[3].flags<0 &&
          scan.now().units[2].recon_contacts[1].flags<0 && event(scan,14,0,1,"RECON_CONTACT"),
          "scan records only hidden in-range positions and sampled cooldowns, privately");
    scan.advance({Action{},Action{1,0,0,0,0},Action{},Action{}});
    check(scan.now().units[1].x>9000 && scan.now().units[0].recon_contacts[1].pos.x==9000 &&
          !event(scan,14,0,-2,"RECON_CONTACT"),"between scans the sampled position remains unchanged");
    until(scan,20); check(scan.now().units[0].scan_t==20,"fresh scan clock");
    until(scan,60); check(scan.now().units[0].scan_t==60,"sixth scan sample at end of lifetime");
    play(scan); check(scan.now().entities.empty() && scan.now().units[0].beacon_t==0,"detector expires");
    auto whip=Loadout{}; whip.melee=Melee::LASER_WHIP;
    auto destroyed=duel(survey,whip,3500);
    play(destroyed,core,{0,0,2,-1,0}); until(destroyed,6);
    check(destroyed.now().entities.empty() && destroyed.now().units[0].beacon_t==0,"enemy whip destroys radar");
    until(destroyed,12); check(destroyed.now().units[0].scan_t<0,"destroyed detector cannot report");
}
void parry_and_buckler() {
    auto defender=firmware(Os::PARRY_REPLY); defender.os[1]=Os::BUCKLER_EX;
    auto shooter=kit({M::MISSILE,M::DUAL_SALVO,M::MISSILE});
    auto w=duel(shooter,defender,3750);
    play(w,{},guard);
    check(w.now().units[1].guard_t==2 && w.now().units[1].guard_cd==29,"short guard and buckler cooldown");
    play(w,fire);
    int blocks=0, impact=0;
    for (const auto& e:w.now().events) if(e.code==5) {++blocks; impact+=e.imp;}
    check(blocks==2 && impact==6 && w.now().units[1].attn==90 &&
          w.now().units[1].reply_t==12,"one buckler award and one parry charge per contact batch");
    until(w,5); play(w,{},core_back);
    check(event(w,1,1,-2,"REPLY_PULSE") && w.now().units[1].reply_t==0,"banked fixed projectile fires once");
    const auto* reply=event(w,3,1,0,"REPLY_PULSE");
    check(reply && reply->dmg==6 && reply->imp==18,"reply uses its own damage and impact");
    play(w,{},core_back); check(!event(w,1,1),"consumed reply cannot fire twice");
    auto expired=duel(kit({M::MISSILE}),defender,3750);
    play(expired,{},guard); play(expired,fire); until(expired,14); play(expired,{},core_back);
    check(!event(expired,1,1),"reply expires after twelve opportunities");
}
void impact_and_neural() {
    auto blind=firmware(Os::BLIND_OVERDRIVE);
    auto close=duel(blind,Loadout{});
    play(close,fire); const auto* h=event(close,3,0,1);
    check(h && h->imp==10,"zero latency blind impact penalty");
    m1::Config low; low.max_attn=40;
    auto lag_kit=kit({M::MISSILE}); lag_kit.os[0]=Os::BLIND_OVERDRIVE;
    auto lag=duel(lag_kit,Loadout{},3400,low); until(lag,6); play(lag,fire);
    while (lag.now().t<12 && !event(lag,3,0,1)) play(lag);
    h=event(lag,3,0,1); check(h && h->imp==23,"four-step target lag grants fifteen percent impact");
    auto charged=kit({M::BAZOOKA}); charged.os[0]=Os::OVERCHARGE_CORE;
    auto boosted=duel(charged,Loadout{}); play(boosted,fire);
    while (boosted.now().t<12 && !event(boosted,3,0,1)) play(boosted);
    h=event(boosted,3,0,1); check(h && h->dmg==11,"ten percent integer rocket damage");
    auto missile=kit({M::MISSILE}); missile.os[0]=Os::OVERCHARGE_CORE;
    for (bool neural:{false,true}) {
        missile.chip=neural ? Chip::NEURAL_CHIP : Chip::BALANCED_CHIP;
        auto effective=duel(missile,{}); play(effective,fire);
        while (effective.now().t<10 && !event(effective,3,0,1)) play(effective);
        h=event(effective,3,0,1);
        check(h && h->dmg==(neural?5:7),"one-point bonus requires six effective damage before overcharge");
    }
    auto cqc=Loadout{}; cqc.chip=Chip::CQC_CHIP;
    auto target=firmware(Os::OVERCHARGE_CORE); target.frame=Frame::HEAVY_FRAME;
    auto near=duel(cqc,target); play(near,fire); h=event(near,3,0,1);
    check(h && h->imp==13,"CQC and incoming frame/core factors compose before truncation");
    cqc.chip=Chip::NEURAL_CHIP;
    auto n=duel(cqc,Loadout{}); play(n,fire); h=event(n,3,0,1);
    check(h && h->dmg==3 && h->imp==12,"neural ranged damage");
    auto stall=duel(Loadout{},cqc); play(stall,fire); until(stall,8);
    check(stall.now().units[1].attn==88,"neural stall lasts eight steps");
    play(stall); check(stall.now().units[1].attn==91,"neural recovers after eight steps");
}
void melee_siphon_and_direct() {
    auto vamp=firmware(Os::VAMP_SIPHON); vamp.melee=Melee::LASER_WHIP;
    World sweep(flat(),{vamp,{}, {},{}},{{4000,5000},{4550,7000},{4550,3000},{3000,5000}});
    play(sweep,blade); until(sweep,6);
    check(event(sweep,3,0,1,"LASER_WHIP") && event(sweep,3,0,2,"LASER_WHIP") &&
          !event(sweep,3,0,3) && sweep.now().units[0].attn==93 && sweep.now().units[0].siphon_left==3,
          "FFA sweep earns attention and one siphon use across two hits");
    auto repair=duel(vamp,{});
    play(repair,{},return_fire);
    check(repair.now().units[0].ap==repair.max_ap(0)-4,"incoming pulse leaves four armor to repair");
    play(repair,blade); until(repair,7);
    check(repair.now().units[0].ap==repair.max_ap(0),"valid melee restores four armor");
    auto dry=duel(vamp,Loadout{},18000); play(dry,fire,return_fire);
    check(dry.now().units[0].attn==94 && dry.now().units[1].attn==97,"siphon firing stalls one regen step");
    m1::Config long_fight; long_fight.max_ap=500;
    auto use_limit=duel(vamp,Loadout{},3400,long_fight);
    int awards=0;
    for (int i=0;i<90;++i) {
        play(use_limit,blade);
        if (event(use_limit,14,0,-2,"VAMP_SIPHON")) ++awards;
    }
    check(awards==4 && use_limit.now().units[0].siphon_left==0,"fifth swing cannot refresh the siphon");
    auto sharp=firmware(Os::DIRECT_BOOST); auto ordinary=duel(sharp,Loadout{});
    play(ordinary,fire); check(event(ordinary,3,0,1)->dmg==3,"direct firmware ordinary damage penalty");
}
void stagger_damage_by_weapon() {
    struct Case { Melee weapon; int ordinary; int boosted; };
    const Case cases[]={{Melee::PULSE_BLADE,30,34},{Melee::PILE_BUNKER,49,54},{Melee::LASER_WHIP,22,24}};
    for (const auto& sample:cases) for (bool boosted:{false,true}) {
        auto attacker=kit({M::PULSE_RIFLE,M::HIGH_IMPACT}); attacker.melee=sample.weapon;
        if (boosted) attacker.os[0]=Os::DIRECT_BOOST;
        m1::Config cfg; cfg.max_attn=38;
        auto w=duel(attacker,Loadout{},3000,cfg);
        play(w,fire,{0,0,2,-1,0}); check(w.now().units[1].mode=="STAGGER","opening impact breaches attention");
        play(w,blade);
        while (w.now().t<12 && !event(w,8)) play(w);
        const auto* hit=event(w,8,0,1,name(sample.weapon));
        check(hit && hit->dmg==(boosted?sample.boosted:sample.ordinary),"three weapons and both direct multipliers");
    }
}
void perfect_guard_and_status() {
    auto cool=firmware(Os::EMERGENCY_COOL);
    auto gun=kit({M::PULSE_RIFLE,M::HIGH_IMPACT});
    m1::Config cfg; cfg.max_ap=5; cfg.max_attn=30;
    auto rescue=duel(gun,cool,3400,cfg); play(rescue,fire);
    check(rescue.now().units[1].ap==1 && rescue.now().units[1].attn==20 &&
          rescue.now().units[1].mode=="STAGGER" && event(rescue,14,1,-2,"EMERGENCY_COOL"),
          "surviving below one quarter of an odd armor cap restores 20 attention without canceling stagger");
    cfg.max_ap=4;
    auto lethal=duel(gun,cool,3400,cfg); play(lethal,fire);
    check(lethal.now().units[1].ap==0 && !event(lethal,14,1,-2,"EMERGENCY_COOL"),
          "lethal hits do not trigger cooling");
    cfg.max_ap=38;
    auto armor=firmware(Os::ASSAULT_ARMOR);
    auto reflect=duel(gun,armor,3750,cfg); play(reflect,fire);
    while (reflect.now().t<8 && !event(reflect,14,1,-2,"ASSAULT_ARMOR")) play(reflect);
    const auto* shock=event(reflect,3,1,0,"ASSAULT_ARMOR");
    check(shock && shock->dmg==0 && shock->imp==15 && reflect.now().units[1].mode=="STAGGER",
          "armor first stagger emits 15 impact at 1.75 meters");
    play(reflect);
    check(reflect.now().units[0].x==2000,"armor shock cannot knock a target off a ledge");
}
void armor_and_falls() {
    auto map=flat(); map.grid[10][8]='~';
    World fall(map,{{},{}},{{2000,5000},{3600,5000}});
    play(fall,blade); until(fall,8);
    auto credited=event(fall,10,0,1);
    check(credited && fall.winner==0 && fall.reason=="ABYSS" && fall.kills(0)==1 &&
          fall.out_at(1)==8 && fall.now().units[1].vx==0,"actual blade knockback earns abyss kill");
    auto heavy=Loadout{}; heavy.frame=Frame::HEAVY_FRAME;
    World brace(map,{{},heavy},{{2000,5000},{3600,5000}});
    play(brace,blade); until(brace,8);
    check(brace.now().units[1].alive && brace.now().units[1].x<4000,"heavy frame survives shorter displacement");
    for (int collapse:{36,37}) {
        auto deck=flat(); deck.waves[10][8]='0';
        m1::Config cfg; cfg.shrink_start=collapse;
        World after(deck,{{},{}},{{2000,5000},{3800,5000}},cfg);
        play(after,blade); until(after,collapse+1);
        check(event(after,10,collapse==36?0:-1,1),"abyss attribution is the last 30 movement steps inclusive");
    }
    auto wall=flat(); wall.grid[10][8]='#'; wall.waves[10][7]='0';
    m1::Config cfg; cfg.shrink_start=10;
    World stopped(wall,{{},{}},{{2000,5000},{3600,5000}},cfg);
    play(stopped,blade); until(stopped,11);
    check(event(stopped,10,-1,1),"a fully blocked impact does not acquire abyss credit");
    auto center=flat(); center.waves[10][8]='0';
    cfg.shrink_start=7;
    World balanced(center,{{},{},{},{}},{{2400,5000},{4000,5000},{5600,5000},{15000,5000}},cfg);
    balanced.advance({blade,{},Action{0,0,2,-1,0},{}});
    until(balanced,8);
    check(event(balanced,10,-1,1),"opposed knockbacks cancel before attribution on a collapsing tile");
}

void four_seats() {
    auto map=flat(); map.grid[10][24]='"';
    std::vector<Vec> starts{{2000,5000},{3500,5000},{12000,5000},{15000,5000}};
    std::vector<Loadout> kits(4);
    World w(map,kits,starts);
    check(w.now().units[2].vis_mask==12,"four-seat fog masks use each observer's distance");
    w.advance({}, {false,true,false,true});
    check(!w.done && w.out_at(1)==1 && w.out_at(3)==1 && w.now().units[2].alive,"four-seat partial forfeits");
    w.advance({}, {false,false,true,false});
    check(w.done && w.reason=="FORFEIT" && w.winner==0 && w.out_at(0)==-1 && w.out_at(2)==2 &&
          w.ffa_score_twice(0)==6 && w.ffa_score_twice(2)==4 &&
          w.ffa_score_twice(1)==1 && w.ffa_score_twice(3)==1,"tied elimination placements");
    m1::Config cfg; cfg.max_steps=1;
    World timeout(map,kits,starts,cfg); play(timeout);
    check(timeout.done && timeout.winner==-1 && timeout.reason=="TIME" &&
          timeout.ffa_score_twice(2)==3,"four-way timeout ties survivors");
}
}
int main() {
    try {
        hardware_and_clocks(); scheduling_and_cancel(); beacons(); parry_and_buckler(); impact_and_neural(); melee_siphon_and_direct(); perfect_guard_and_status();
        stagger_damage_by_weapon(); armor_and_falls(); four_seats();
        std::cout<<"M2 units: hardware, five core OS, eight passive firmwares, locked casts, attribution and four-seat rules passed\n";
    } catch (const std::exception& e) {
        std::cerr<<"M2 units: "<<e.what()<<'\n'; return 1;
    }
}
