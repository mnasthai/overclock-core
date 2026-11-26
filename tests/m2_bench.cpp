// Time the complete integer step only when the input snapshot contains 14
// live entities owned by each of four still-live pilots. Populate via ACT=1.
#include "../core/m2_engine.hpp"
#include <chrono>
#include <iomanip>
#include <iostream>

int main() {
    using M=m2::Module;
    using Clock=std::chrono::steady_clock;
    m1::Map deck;
    deck.id="saturation";
    deck.grid.assign(64,std::string(120,'*'));
    deck.waves.assign(64,std::string(120,'.'));
    for (auto& row:deck.grid) row.front()=row.back()='#';
    for (auto* row:{&deck.grid.front(),&deck.grid.back()})
        std::fill(row->begin(),row->end(),'#');

    std::vector<m2::Loadout> kits;
    const std::array<std::array<M,6>,4> slots{{
        {M::SHOTGUN_PELLET,M::DUAL_SALVO,M::SHOTGUN_PELLET,M::SHOTGUN_PELLET,M::SHOTGUN_PELLET,M::GRAV_WELL},
        {M::SHOTGUN_PELLET,M::DUAL_SALVO,M::SHOTGUN_PELLET,M::SHOTGUN_PELLET,M::SHOTGUN_PELLET,M::PROX_MINE},
        {M::SHOTGUN_PELLET,M::DUAL_SALVO,M::SHOTGUN_PELLET,M::SHOTGUN_PELLET,M::SHOTGUN_PELLET,M::DRONE_POD},
        {M::SHOTGUN_PELLET,M::DUAL_SALVO,M::SHOTGUN_PELLET,M::SHOTGUN_PELLET,M::SHOTGUN_PELLET,M::MISSILE}
    }};
    const char* profiles[]={"pile","gravity","rail","trail"};
    for (int seat=0; seat<4; ++seat) {
        auto kit=m2::preset(profiles[seat]);
        kit.cap=6;
        kit.os={m2::Os::NONE,m2::Os::NONE};
        kit.slots=slots[seat];
        kits.push_back(kit);
    }
    const std::vector<m1::Vec> starts{{13000,11000},{47000,11000},{13000,21000},{47000,21000}};
    auto trail_kits=kits;
    for (auto& kit:trail_kits)
        kit.slots={M::SHOTGUN_PELLET,M::TRIG_TRAIL,M::SHOTGUN_PELLET,M::SHOTGUN_PELLET,M::DUAL_SALVO,M::SHOTGUN_PELLET};
    std::vector<long long> times;
    long long digest=0;
    int contacts=0, triggers=0;
    constexpr int samples_per_case=1200;
    std::array<int,2> collected{};
    for (int run=0; run<=16000 && times.size()<2*samples_per_case; ++run) {
        int scenario=run%2;
        if (collected[scenario]>=samples_per_case) continue;
        m2::World world(deck,scenario ? trail_kits : kits,starts);
        for (int t=0; t<100 && !world.done && collected[scenario]<samples_per_case; ++t) {
            std::array<m1::Action,4> actions{};
            std::array<int,4> owned{};
            for (const auto& p:world.now().entities) ++owned[p.owner];
            const bool saturated=owned==std::array<int,4>{14,14,14,14} &&
                std::all_of(world.now().units.begin(),world.now().units.end(),[](const auto& u){return u.alive;});
            for (int i=0; i<4; ++i) {
                const auto& me=world.now().units[i];
                const auto& target=world.now().units[i^1];
                actions[i]={0,(t%12<6)?1:-1,1,target.x-me.x,target.y-me.y+((run%19)-9)*90};
            }
            const auto begin=Clock::now();
            world.advance(actions);
            const auto end=Clock::now();
            if (run && saturated) {
                ++collected[scenario];
                times.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(end-begin).count());
                digest+=world.now().t+world.now().units[2].x;
                for (const auto& p:world.now().entities) digest+=p.x+p.y;
                for (const auto& e:world.now().events) {
                    contacts+=(e.code==3 || e.code==4 || e.code==5);
                    triggers+=e.code==9;
                }
            }
        }
    }
    if (times.size()<2*samples_per_case || !contacts || !triggers) {
        std::cerr<<"Insufficient full-capacity combat: "<<collected[0]<<"/"<<collected[1]
                 <<" steps, "<<contacts<<" contacts, "<<triggers<<" fuses\n";
        return 1;
    }
    std::sort(times.begin(),times.end());
    long long total=0;
    for (auto sample:times) total+=sample;
    const double mean=double(total)/times.size()/1000.0;
    const auto late=std::count_if(times.begin(),times.end(),[](auto ns){return ns>=100000;});
    std::cout<<std::fixed<<std::setprecision(3)<<"{\"seats\":4,\"entities_per_seat\":14,\"samples\":"<<times.size()
             <<",\"mean_us\":"<<mean<<",\"p95_us\":"<<times[times.size()*95/100]/1000.0
             <<",\"p99_us\":"<<times[times.size()*99/100]/1000.0<<",\"max_us\":"<<times.back()/1000.0
             <<",\"at_or_over_100_us\":"<<late<<",\"contacts\":"<<contacts<<",\"triggers\":"<<triggers
             <<",\"mixed_steps\":"<<collected[0]<<",\"trail_steps\":"<<collected[1]<<",\"checksum\":"<<digest<<"}\n";
    return times[times.size()*99/100]<100000 && mean<100.0 ? 0 : 1;
}
