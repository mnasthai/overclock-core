// Rule oracles from Spec §§2 and 6. All actions enter through World::advance.
#include "../core/m1_engine.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using namespace m1;

void expect(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

Map flat(int x0=2000, int x1=3300) {
    Map m;
    m.id="flat";
    m.grid.assign(12,std::string(48,'.'));
    m.waves=m.grid;
    m.spawn={Vec{x0,2750},Vec{x1,2750}};
    return m;
}

const Event* event(const World& w, int code) {
    for (auto& e : w.now().events) if (e.code==code) return &e;
    return nullptr;
}

const Action shoot{0,0,1,1,0}, blade{0,0,2,1,0}, dash{0,0,3,1,0}, shield{0,0,4,-1,0};

void expect_inert(const Unit& u) {
    expect(!u.alive && u.mode=="FREE" && u.ph==0 && u.vx==0 && u.vy==0,
           "eliminated body must be inert");
    expect(u.cast_cd==0 && u.rech_cd==0 && u.qb_cd==0 && u.guard_cd==0 && u.melee_cd==0,
           "eliminated body cooldowns must be zero");
    expect(u.stagger_t==0 && u.slow_t==0 && u.guard_t==0 && u.qb_iframe==0 && u.vis_mask==0,
           "eliminated body status timers must be zero");
}

void first_bursts() {
    World w(flat(2000,17000));
    std::vector<int> fired;
    for (int t=0; t<=26; ++t) {
        w.advance({shoot,{}});
        if (auto e=event(w,1)) {
            int slot=int(fired.size())%3;
            fired.push_back(t);
            auto& u=w.now().units[0];
            expect(e->aux==slot && u.pc==(slot+1)%3, "wrong firing slot/pc");
            expect(u.cast_cd==(slot==2?0:3) && u.rech_cd==(slot==2?17:0), "wrong cooldown");
        }
    }
    expect(fired==std::vector<int>({0,4,8,26}), "fire clock");
}

void range_and_walls() {
    const int cases[][3]={{6000,4,12},{8000,2,7},{9000,1,4},{9001,1,0}};
    for (const auto& c : cases) {
        World w(flat(2000,2880+c[0]));
        w.advance({shoot,{}});
        while (w.now().t<12 && !w.now().entities.empty()) w.advance({});
        auto e=event(w,c[0]>9000?4:3);
        expect(e && e->dmg==c[1] && e->imp==c[2] && e->x==2400+c[0], "range/swept contact");
        expect(w.now().units[1].ap==100-c[1] && w.now().entities.empty(), "range applied once");
    }
    auto m=flat(2000,5300);
    for (auto& row : m.grid) row[7]='#';
    World w(m);
    for (int i=0; i<10; ++i) w.advance({Action{1,0,1,1,0},{}});
    expect(w.now().units[0].x<=3500-400 && w.now().units[1].ap==100,"wall blocks bodies and shots");

    World a(flat()), b(flat());
    a.advance({Action{1,1,0,0,0},{}});
    b.advance({Action{1000000,1000000,0,0,0},{}});
    int dx=a.now().units[0].vx, dy=a.now().units[0].vy;
    expect(dx>=267 && dx<=269 && dy==dx && dx==b.now().units[0].vx, "diagonal normalization");
}

void shields_and_blades() {
    World w(flat(2000,5100));
    w.advance({shoot,shield});
    expect(w.now().units[1].guard_t==5,"shield deployment");
    w.advance({});
    auto block=event(w,5);
    expect(block && !block->dmg && block->imp==2 && w.now().units[1].ap==100, "front shield");
    expect(!event(w,3) && w.now().entities.empty(), "shield consumes the round");
    for (bool front : {true,false}) {
        World duel(flat(2000,4100));
        for (int t=0;t<=6;++t) {
            Action guard=front?shield:Action{0,0,4,1,0};
            duel.advance({t==0?blade:Action{},t==4?guard:Action{}});
        }
        auto hit=event(duel,3);
        expect(hit && hit->dmg==22 && hit->imp==(front?70:35), "guarded melee impact");
        expect(bool(event(duel,6))==front,"shield break arc");
        duel.advance({});
        expect(!event(duel,3) && duel.now().units[1].ap==78, "blade hit deduplication");
    }
}

void resource_and_projectile_windows() {
    Config cfg;
    cfg.pulse_imp=95;
    World low(flat(),cfg);
    low.advance({shoot,{}});
    low.advance({Action{},Action{0,0,1,-1,0}});
    expect(low.now().units[1].attn==5 && low.now().units[1].pc==1,
           "active cost below ten preserves ACS and accepts the shot");
    auto m=flat(2000,19000);
    m.grid[5][4]='*';
    World focus(m);
    focus.advance({shoot,{}});
    expect(focus.now().units[0].attn==100,"focus tile returns six ACS on a mobile firing step");

    cfg=Config{};
    cfg.pulse_speed=100;  // Reach the owner's round before its self-hit window opens.
    World own(flat(2000,19000),cfg);
    own.advance({shoot,{}});
    own.advance({Action{1,0,0,0,0},{}});
    own.advance({});
    expect(own.now().units[0].ap==100 && own.now().entities.front().age==3,"self immunity at ages 0..2");
    own.advance({});
    auto hit=event(own,3);
    expect(hit && hit->actor==0 && hit->target==0 && hit->dmg==4 && hit->imp==12,"self hit at age 3");

    for (int shot_step=0; shot_step<=4; ++shot_step) {
        int target=7000;
        int shooter=target+800*std::min(shot_step,3)+1500;
        World w(flat(shooter,target));
        for (int t=0; t<=shot_step; ++t) {
            Action incoming = t==shot_step ? Action{0,0,1,-1,0} : Action{};
            w.advance({incoming,t==0?dash:Action{}});
        }
        bool vulnerable=shot_step==0 || shot_step==4;
        expect(bool(event(w,3))==vulnerable,"QB projectile immunity only on all three displacement steps");
    }
    World guard(flat(2000,19000));
    guard.advance({Action{1,0,4,0,1},{}});
    expect(guard.now().units[0].vx==190 && guard.now().units[0].guard_t==5,"half-speed guard");
    guard.advance({Action{0,0,3,1,0},{}});
    auto& u=guard.now().units[0];
    expect(u.mode=="QB" && u.aimx==1024 && u.aimy==0 && u.guard_t==0,"guard cancels into a new QB heading");
}

void gaps_and_waves() {
    for (int start : {2250,2750}) {
        auto m=flat(start,19000);
        for (auto& row : m.grid) row.replace(6,4,"~~~~");
        World w(m);
        w.advance({dash,{}});
        expect(w.now().units[0].x==start && w.now().units[0].qb_iframe, "QB prep");
        for (int i=1;i<=3;++i) {
            w.advance({});
            expect(w.now().units[0].x==start+800*i, "QB exact displacement");
            if (i<3) expect(w.now().units[0].alive && w.now().units[0].qb_iframe,"QB first two gap steps");
        }
        if (start==2250) {
            auto fall=event(w,10);
            expect(w.done && w.winner==1 && w.reason=="ABYSS" && fall && fall->actor==-1, "short jump falls");
        } else {
            w.advance({});
            expect(!w.done && w.now().units[0].mode=="FREE", "QB clears 2m");
        }
    }
    auto m=flat(2000,19000);
    m.waves[5][4]='0';
    Config cfg;
    cfg.shrink_start=2;
    World w(m,cfg);
    w.advance({}); w.advance({});
    expect(w.now().wave==-1 && !w.done, "wave before boundary");
    w.advance({});
    expect(w.now().wave==0 && event(w,12) && event(w,10) && w.reason=="ABYSS", "wave and fall event frame");
}

void stagger_and_sensor_history() {
    Config cfg;
    cfg.pulse_imp=100;  // Allows one independent pulse to probe each recovery boundary.
    for (int attempt=25;attempt<=29;++attempt) {
        World w(flat(),cfg);
        w.advance({shoot,{}});
        expect(event(w,3) && event(w,7) && w.now().units[1].ap==96, "breaking hit uses ordinary damage");
        for (int t=1;t<=24;++t) {
            auto before=w.now().units[1];
            expect(before.mode=="STAGGER" && before.stagger_t==25-t && before.attn==0, "full stagger window");
            w.advance({t==4?shoot:Action{}, Action{1,0,3,1,0}});
            expect(w.now().units[1].x==before.x, "stagger input lock");
            if (t==4) expect(event(w,3) && event(w,3)->dmg==4 && !event(w,7),
                             "ranged hit retains ordinary damage during stagger");
        }
        expect(w.now().units[1].mode=="FREE" && w.now().units[1].attn==100, "recovery at S25");
        while (w.now().t<attempt) w.advance({});
        w.advance({shoot,{}});
        expect(w.now().units[1].attn==(attempt==29?0:1) && bool(event(w,7))==(attempt==29),
               "four protected steps");
    }
    cfg.pulse_imp=90;
    World w(flat(),cfg);
    while (w.now().t<99) w.advance({});
    expect(w.now().units[1].seen_t==99,"S99 observation");
    w.advance({shoot,{}});
    expect(w.now().units[1].attn==10 && w.now().units[1].seen_t==99, "S100 monotone observation");
    for (int i=0;i<7;++i) w.advance({});
    expect(w.now().t-w.now().units[1].seen_t==8 && w.at(99).t==99, "history at full lag");
}

void staggered_ranged_damage() {
    const int cases[][3]={{6000,4,12},{8000,2,7},{9000,1,4},{9001,1,0}};
    for (const auto& c : cases) {
        Config cfg;
        // An extended, stationary training blade establishes stagger before the range probe.
        cfg.blade_reach=20000; cfg.blade_speed=0; cfg.blade_imp=100;
        World w(flat(2000,2880+c[0]),cfg);
        w.advance({blade,{}});
        while (w.now().t<7) w.advance({});
        expect(event(w,3) && event(w,7) && w.now().units[1].mode=="STAGGER",
               "range probe starts with an already staggered target");
        while (w.now().units[0].mode!="FREE") w.advance({});
        int original_ap=w.now().units[1].ap;
        w.advance({shoot,{}});
        while (!w.now().entities.empty()) w.advance({});
        const auto* hit=event(w,c[0]>9000?4:3);
        expect(hit && hit->source_id=="PULSE_RIFLE" && hit->dmg==c[1] && hit->imp==c[2]
               && !event(w,8), "staggered ranged hit keeps range damage, impact and event code");
        expect(w.now().units[1].ap==original_ap-c[1] && w.now().units[1].mode=="STAGGER",
               "ranged hit against stagger applies ordinary armor damage");
    }
    Config cfg;
    cfg.pulse_imp=100;
    World w(flat(),cfg);
    w.advance({shoot,{}});
    w.advance({blade,{}});
    while (w.now().t<8) w.advance({});
    const auto* direct=event(w,8);
    expect(direct && direct->source_id=="PULSE_BLADE" && direct->dmg==30 && direct->imp==35,
           "melee retains stagger direct-hit multiplier");
}

void elimination_state() {
    Config cfg;
    cfg.max_ap=4;
    World hp(flat(),cfg);
    hp.advance({shoot,Action{1,0,1,1,0}});
    const auto& dead=hp.now().units[1];
    expect(hp.done && hp.reason=="HP_KO" && hp.winner==0 && dead.x==3680 && dead.y==2750
           && dead.ap==0 && dead.attn==82 && dead.aimx==1024 && dead.pc==1,
           "HP elimination retains its settled position, resources, heading and pipeline");
    expect_inert(dead);

    auto m=flat(2000,19000);
    m.grid[5][4]='~';
    World abyss(m);
    abyss.advance({Action{1,0,1,1,0},{}});
    const auto& fallen=abyss.now().units[0];
    expect(abyss.done && abyss.reason=="ABYSS" && fallen.x==2380 && fallen.y==2750
           && fallen.ap==100 && fallen.attn==94 && fallen.pc==1,
           "abyss elimination retains settled position and resources without regeneration");
    expect_inert(fallen);

    for (Action starting : {shoot,blade,dash,shield}) {
        for (bool both : {false,true}) {
            World w(flat(2000,19000));
            w.advance({starting,starting});
            const auto before=w.now().units;
            w.advance({},{{true,both}});
            expect(w.done && w.reason=="FORFEIT" && w.winner==(both?-1:1), "forfeit verdict");
            for (int seat=0;seat<2;++seat) {
                const auto& after=w.now().units[seat];
                const auto& previous=before[seat];
                expect(after.x==previous.x && after.y==previous.y && after.aimx==previous.aimx
                       && after.aimy==previous.aimy && after.ap==previous.ap && after.attn==previous.attn
                       && after.pc==previous.pc, "forfeit preserves settled identity and resources");
                if (seat==0 || both) expect_inert(after);
            }
        }
    }
    World recharge(flat(2000,19000));
    for (int t=0;t<=8;++t) recharge.advance({t%4==0?shoot:Action{},{}});
    expect(recharge.now().units[0].rech_cd>0, "forfeit probe has active recharge");
    recharge.advance({},{{true,false}});
    expect_inert(recharge.now().units[0]);

    cfg=Config{}; cfg.pulse_imp=100;
    World staggered(flat(),cfg);
    staggered.advance({shoot,{}});
    expect(staggered.now().units[1].stagger_t==24, "forfeit probe has active stagger");
    const auto before=staggered.now().units[1];
    staggered.advance({},{{false,true}});
    const auto& after=staggered.now().units[1];
    expect(after.ap==before.ap && after.attn==before.attn && after.x==before.x && after.y==before.y,
           "forfeit preserves staggered resources and position");
    expect_inert(after);
}

void double_ko_and_fog() {
    Config cfg;
    cfg.max_ap=4;
    World w(flat(),cfg);
    w.advance({shoot,Action{0,0,1,-1,0}});
    int dead=0;
    for (auto& e : w.now().events) dead+=e.code==11;
    expect(w.done && w.winner==-1 && w.reason=="DOUBLE_KO" && dead==2, "simultaneous HP KO");
    expect_inert(w.now().units[0]);
    expect_inert(w.now().units[1]);

    auto m=flat(2000,14000);
    m.grid[5][28]='"';
    World fog(m);
    expect(fog.now().units[1].vis_mask==2,"fog hides opponent but never self");
    fog.advance({Action{},Action{0,0,1,-1,0}});
    while (fog.now().t<7) {
        expect(fog.now().units[1].vis_mask==3, "six revealed snapshots");
        fog.advance({});
    }
    expect(fog.now().units[1].vis_mask==2, "fog reveal expires at seventh snapshot");
}
}

int main() {
    try {
        for (m1::I64 root : {2LL,3LL,255LL,1024LL,65535LL,1000001LL,2147483648LL,3037000499LL}) {
            const auto square=root*root;
            expect(m1::isqrt(square-1)==root-1 && m1::isqrt(square)==root && m1::isqrt(square+1)==root,
                   "integer root at a square boundary");
        }
        expect(m1::isqrt(INT64_MAX)==3037000499LL && m1::isqrt(0)==0 && m1::isqrt(1)==1,
               "integer root endpoints");
        first_bursts(); range_and_walls(); shields_and_blades(); resource_and_projectile_windows(); gaps_and_waves();
        stagger_and_sensor_history(); staggered_ranged_damage(); elimination_state(); double_ko_and_fog();
        std::cout << "M1 rule boundaries passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
