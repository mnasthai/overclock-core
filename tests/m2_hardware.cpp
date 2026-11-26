#include "../core/m1_io.hpp"
#include "../core/m2_engine.hpp"
#include <iostream>

namespace {
using namespace m2;
constexpr m1::Action east{1,0,0,0,0}, west{-1,0,0,0,0}, dash{0,0,3,1,0};
constexpr m1::Vec home{5250,5250}, away{21500,5250};

void require(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
m1::Map deck() {
    m1::Map map;
    map.grid.assign(40,std::string(48,'.')); map.waves=map.grid;
    return map;
}
void play(World& w,m1::Action a={},m1::Action b={}) { w.advance({a,b,{},{}}); }
void advance_to(World& w,int t) {
    while (w.now().t<t && !w.done) play(w);
    require(w.now().t==t,"world finished before test boundary");
}
void frames() {
    for (Frame frame:{Frame::LIGHT_FRAME,Frame::STD_FRAME,Frame::HEAVY_FRAME}) {
        Loadout kit; kit.frame=frame;
        World w(deck(),{kit,{}},{home,away});
        UnitStats st(kit,{});
        int step=st.slide/st.accel_steps;
        for (int i=1;i<=st.accel_steps;++i) {
            play(w,east); require(w.now().units[0].vx==step*i,"slide acceleration");
        }
        for (int i=1;i<=2*st.accel_steps;++i) {
            play(w,west); require(w.now().units[0].vx==st.slide-step*i,"slide reversal");
        }
    }
}
void quick_and_assault() {
    Loadout quick,assault;
    quick.booster=Booster::QUICK_BOOSTER; assault.booster=Booster::ASSAULT_BOOSTER;
    World w(deck(),{quick,assault},{home,away});
    play(w,dash,{0,0,3,-1,0});
    require(w.now().units[0].attn==92 && w.now().units[1].attn==84,"boost costs");
    require(w.now().units[0].qb_iframe && !w.now().units[1].qb_iframe,"windup lengths");
    play(w); require(w.now().units[0].vx==550 && w.now().units[1].vx==0,"quick first displacement");
    play(w); require(w.now().units[0].vx==550 && w.now().units[1].vx==-800,"locked approach");
    play(w); require(w.now().units[0].qb_chain_t==6 && w.now().units[0].qb_cd==12,"second burst opens");
    play(w,{0,0,3,0,1});
    require(w.now().units[0].qb_stage==2 && w.now().units[0].attn==84,"independent second heading and cost");
    play(w); require(w.now().units[0].vy==550 && !w.now().units[0].qb_iframe,"second burst loses late immunity");
    play(w); require(w.now().units[0].vy==550 && w.now().units[1].x==away.x-3200,"total assault distance");
    advance_to(w,9);
    require(w.now().units[0].qb_cd==7 && !w.now().units[0].qb_chain_t &&
            w.now().units[1].mode=="FREE" && w.now().units[1].qb_cd==9,"recovery, no free third burst");

    World expiry(deck(),{quick,{}},{home,away});
    play(expiry,dash); advance_to(expiry,10); play(expiry,dash);
    require(expiry.now().units[0].mode=="FREE" && expiry.now().units[0].qb_cd==5,"six eligible steps only");
    m1::Config low; low.max_attn=24; low.regen=0;
    World budget(deck(),{quick,{}},{home,away},low);
    play(budget,{0,0,1,1,0},{0,0,2,1,0});
    require(budget.now().units[0].attn==18 && !budget.now().units[1].melee_cd,
            "cannot start a melee swing one attention short");
    play(budget,dash); advance_to(budget,5); play(budget,dash);
    require(budget.now().units[0].attn==10 && budget.now().units[0].mode=="FREE" &&
            budget.now().units[0].qb_chain_t==5,"second dash requires its own full payment");
    play(budget,{0,0,4,1,0});
    require(budget.now().units[0].mode=="GUARD" && budget.now().units[0].attn==10,
            "defensive guard preserves the active floor");
    play(budget,{0,0,3,0,1});
    require(budget.now().units[0].mode=="GUARD" && budget.now().units[0].aimy==0,
            "unaffordable dash cannot cancel or turn a guard");
    for (const auto& kit:{quick,assault}) {
        UnitStats st(kit,{});
        auto map=deck();
        for (auto& row:map.grid) {
            int from=(home.x+st.qb_step)/map.cell;
            int to=(home.x+st.qb_step*st.qb_travel)/map.cell;
            for (int i=from;i<=to;++i) row[i]='~';
        }
        World gap(map,{kit,{}},{home,away});
        play(gap,dash);
        advance_to(gap,st.qb_pre+st.qb_gap_steps);
        require(gap.now().units[0].alive,"cross allowed pit steps");
        play(gap); require(gap.done && gap.reason=="ABYSS","last burst step must land on deck");
    }
}
void observations() {
    m1::Config cfg; cfg.max_attn=20; cfg.regen=0;
    for (Chip chip:{Chip::CQC_CHIP,Chip::NEURAL_CHIP}) {
        Loadout kit; kit.chip=chip;
        World w(deck(),{kit,{},{},{}},{home,{10250,5250},{11750,5250},{13250,5250}},cfg);
        advance_to(w,10);
        const auto& u=w.now().units[0];
        std::array<int,4> expected=chip==Chip::CQC_CHIP ? std::array<int,4>{10,8,4,2} :
                                                        std::array<int,4>{10,4,4,8};
        require(u.seen_t==4 && u.unit_seen_t==expected,"per-target and projectile sample times");
        auto wire=m1::io::observe(w,0);
        std::istringstream lines(wire);
        std::string row;
        std::getline(lines,row);
        for (int i=0;i<4;++i) {
            std::getline(lines,row);
            auto fields=m1::io::words(row);
            require(fields.size()==38 && std::stoi(fields[24])==expected[i],"extended contestant P row");
        }
    }
    auto map=deck(); map.grid[10][26]='"';
    Loadout far; far.chip=Chip::NEURAL_CHIP;
    World fog(map,{far,{}},{home,{13250,5250}},cfg);
    advance_to(fog,10);
    require(fog.now().units[0].unit_seen_t[1]==4,"hidden distant enemy cannot unlock far-chip sampling");
    require(m1::io::observe(fog,0).find("P 1 -1 0 0 0 ")!=std::string::npos,"unseen enemy fields are masked");
    play(fog,{},{0,0,1,0,1});
    advance_to(fog,16);
    require(fog.now().units[0].unit_seen_t[1]==10,"no premature fog disclosure during reacquisition");
    play(fog); require(fog.now().units[0].unit_seen_t[1]==11,"first discovery uses base delay");
    play(fog); require(fog.now().units[0].unit_seen_t[1]==16,"next sample uses legitimately observed far position");
    advance_to(fog,21);
    require(m1::io::observe(fog,0).find("P 1 -1 0 0 0 ")!=std::string::npos,"unit hides again at the sampled tick");
}
}

int main() {
    try {
        frames(); quick_and_assault(); observations();
        std::cout<<"M2 hardware, all booster windows and per-target observations passed\n";
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<'\n'; return 1;
    }
}
