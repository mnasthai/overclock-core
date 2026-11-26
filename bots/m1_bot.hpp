#pragma once

#include <algorithm>
#include <array>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

// Shared stdin/stdout client for two- and four-seat OVERCLOCK 1 matches.
namespace bot {
struct Unit {
    int seat, alive, vis, x, y, vx, vy, aimx, aimy, ap, attn;
    std::string mode;
    int ph, pc, cast_cd, rech_cd, qb_cd, guard_cd, melee_cd, stagger_t, slow_t, guard_t, qb_iframe;
    int seen_t=0, qb_chain_t=0, qb_stage=0, group_mask=0, break_left=0, core_cd=0;
    int beacon_t=0, reply_t=0, siphon_left=0, scan_t=0;
    std::array<int,4> scan{};
};
struct Projectile {
    int id, owner;
    std::string kind;
    int flags, x, y, vx, vy, r, age, dist_traveled, bounces_left;
};
struct ReconContact {
    int x=0, y=0, seen_t=-1;
    bool qb_cd_zero=false, cast_cd_zero=false;
};
struct Action { int mx=0, my=0, act=0, ax=0, ay=0; };
struct Loadout {
    std::string frame_id="STD_FRAME", booster_id="STD_BOOSTER", chip_id="BALANCED_CHIP", melee_id;
    std::array<std::string,2> os;
    int cap=0;
    std::vector<std::string> slots;
};
struct Match {
    int seat=0, cell=0, cols=0, rows=0, shrink_start=0, shrink_every=0;
    int t=0, seen=0, wave=-1;
    std::vector<std::string> terrain, waves;
    std::vector<Loadout> loadouts;
    std::vector<Unit> units;
    std::vector<Projectile> entities;
    std::array<ReconContact,4> recon_contacts{};
};

inline bool line(std::string& s) {
    if (!std::getline(std::cin, s)) return false;
    if (!s.empty() && s.back()=='\r') s.pop_back();
    return true;
}

template<typename... T>
bool fields(const std::string& s, const char* tag, T&... values) {
    std::istringstream in(s);
    std::string word;
    if (!(in >> word) || word != tag || !(in >> ... >> values)) return false;
    return !(in >> word);
}

inline bool grid(std::vector<std::string>& grid, int rows, int cols, const char* alphabet) {
    for (int i=0; i<rows; ++i) {
        std::string row;
        if (!line(row) || int(row.size()) != cols || row.find_first_not_of(alphabet) != std::string::npos)
            return false;
        grid.push_back(row);
    }
    return true;
}

enum class LoadoutFormat { invalid, original, hardware };

inline bool loadout_id(const std::string& id) {
    return !id.empty() && id.front()>='A' && id.front()<='Z' &&
        id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")==std::string::npos;
}

inline LoadoutFormat parse_loadout(const std::string& line, int expected_seat, Loadout& output) {
    std::istringstream in(line);
    std::vector<std::string> fields;
    for (std::string field; in >> field;) fields.push_back(std::move(field));

    constexpr size_t original_count=9; // The original OVERCLOCK 1 header carried exactly three slots.
    constexpr size_t hardware_prefix=9;
    const bool original=fields.size()==original_count;
    if ((!original && (fields.size()<hardware_prefix+3 || fields.size()>hardware_prefix+6)) ||
        fields[0]!="LOADOUT" || fields[1]!=std::to_string(expected_seat)) return LoadoutFormat::invalid;

    Loadout loadout;
    size_t next=2;
    if (!original) {
        loadout.frame_id=fields[next++];
        loadout.booster_id=fields[next++];
        loadout.chip_id=fields[next++];
        if (loadout.frame_id!="STD_FRAME" && loadout.frame_id!="LIGHT_FRAME" && loadout.frame_id!="HEAVY_FRAME")
            return LoadoutFormat::invalid;
        if (loadout.booster_id!="STD_BOOSTER" && loadout.booster_id!="QUICK_BOOSTER" && loadout.booster_id!="ASSAULT_BOOSTER")
            return LoadoutFormat::invalid;
        if (loadout.chip_id!="BALANCED_CHIP" && loadout.chip_id!="CQC_CHIP" && loadout.chip_id!="NEURAL_CHIP")
            return LoadoutFormat::invalid;
    }
    loadout.melee_id=fields[next++];
    if (loadout.melee_id!="PULSE_BLADE" && loadout.melee_id!="PILE_BUNKER" && loadout.melee_id!="LASER_WHIP")
        return LoadoutFormat::invalid;
    for (auto& os : loadout.os) {
        os=fields[next++];
        if (!loadout_id(os) || os=="EMPTY") return LoadoutFormat::invalid;
    }
    const auto& cap=fields[next++];
    if (cap.size()!=1 || cap.front()<'3' || cap.front()>'6') return LoadoutFormat::invalid;
    loadout.cap=cap.front()-'0';
    if (fields.size()-next!=static_cast<size_t>(loadout.cap)) return LoadoutFormat::invalid;
    loadout.slots.assign(fields.begin()+next,fields.end());
    if (!std::all_of(loadout.slots.begin(),loadout.slots.end(),[](const std::string& slot) {
        return loadout_id(slot) && slot!="NONE";
    })) return LoadoutFormat::invalid;

    output=std::move(loadout);
    return original ? LoadoutFormat::original : LoadoutFormat::hardware;
}

inline bool header(Match& m) {
    std::string s, key, map_id;
    if (!line(s) || s!="OVERCLOCK 1" || !line(s)) return false;
    std::istringstream cfg(s);
    if (!(cfg >> key) || key!="CFG") return false;
    while (cfg >> key) {
        auto eq=key.find('=');
        if (eq==std::string::npos) return false;
        int value;
        std::istringstream number(key.substr(eq+1));
        if (!(number >> value) || !number.eof()) return false;
        auto name=key.substr(0,eq);
        if (name=="CELL") m.cell=value;
        if (name=="SHRINK_START") m.shrink_start=value;
        if (name=="SHRINK_EVERY") m.shrink_every=value;
    }
    int mode, count, step_ms, init_ms;
    if (!line(s) || !fields(s,"MODE",mode) || (mode!=0 && mode!=1) ||
        !line(s) || !fields(s,"SEAT",m.seat,count,step_ms,init_ms) ||
        count!=(mode==0 ? 2 : 4) || m.seat<0 || m.seat>=count || m.cell<=0 || m.shrink_every<=0) return false;
    if (!line(s) || !fields(s,"MAP",map_id,m.cols,m.rows) || m.rows<=0 || m.cols<=0
        || !grid(m.terrain,m.rows,m.cols,".#~\"*") || !line(s) || s!="WAVE"
        || !grid(m.waves,m.rows,m.cols,"012345.")) return false;
    LoadoutFormat first_format=LoadoutFormat::invalid;
    m.loadouts.resize(count);
    m.units.resize(count);
    for (int i=0; i<count; ++i) {
        if (!line(s)) return false;
        auto format=parse_loadout(s,i,m.loadouts[i]);
        if (format==LoadoutFormat::invalid || (i>0 && format!=first_format)) return false;
        first_format=format;
    }
    return true;
}

inline bool observation(Match& m) {
    std::string s;
    if (!line(s) || !fields(s,"OBS",m.t,m.seen,m.wave)) return false;
    for (int i=0; i<int(m.units.size()); ++i) {
        auto& u=m.units[i];
        if (!line(s)) return false;
        std::istringstream in(s);
        std::string tag;
        if (!(in >> tag >> u.seat >> u.alive >> u.vis >> u.x >> u.y >> u.vx >> u.vy >> u.aimx >> u.aimy
                 >> u.ap >> u.attn >> u.mode >> u.ph >> u.pc >> u.cast_cd >> u.rech_cd >> u.qb_cd >> u.guard_cd
                 >> u.melee_cd >> u.stagger_t >> u.slow_t >> u.guard_t >> u.qb_iframe) || tag!="P" || u.seat!=i)
            return false;
        u.seen_t=i==m.seat ? m.t : m.seen;
        if (in >> std::ws && !in.eof()) {
            if (!(in >> u.seen_t >> u.qb_chain_t >> u.qb_stage >> u.group_mask >> u.break_left >> u.core_cd
                    >> u.beacon_t >> u.reply_t >> u.siphon_left >> u.scan_t
                    >> u.scan[0] >> u.scan[1] >> u.scan[2] >> u.scan[3]) || (in >> tag)) return false;
        }
    }
    int count;
    if (!line(s) || !fields(s,"E",count) || count<0 || count>15*int(m.units.size())) return false;
    m.entities.clear();
    m.recon_contacts={};
    for (int i=0; i<count; ++i) {
        if (!line(s)) return false;
        std::istringstream in(s);
        Projectile p;
        std::string extra;
        if (!(in >> p.id >> p.owner >> p.kind >> p.flags >> p.x >> p.y >> p.vx >> p.vy >> p.r
                 >> p.age >> p.dist_traveled >> p.bounces_left) || in >> extra) return false;
        if (p.kind=="RECON_CONTACT") {
            const int target=p.flags&3;
            if (p.owner!=m.seat || target==m.seat || target>=int(m.units.size()) ||
                p.flags<0 || p.flags>15 || p.age<0 || p.age>m.t || m.recon_contacts[target].seen_t>=0)
                return false;
            m.recon_contacts[target]={p.x,p.y,m.t-p.age,bool(p.flags&4),bool(p.flags&8)};
        } else {
            m.entities.push_back(p);
        }
    }
    return true;
}

inline const Unit* nearest_visible(const Match& m) {
    const auto& me=m.units[m.seat];
    const Unit* target=nullptr;
    long long best=0;
    for (const Unit& unit : m.units) {
        if (unit.seat==m.seat || !unit.vis || unit.alive!=1) continue;
        const long long dx=unit.x-me.x, dy=unit.y-me.y;
        const auto dist=dx*dx+dy*dy;
        if (!target || dist<best) { best=dist; target=&unit; }
    }
    return target;
}

template<typename Strategy>
int run(Strategy decide) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    Match match;
    if (!header(match)) return 1;
    while (observation(match)) {
        Action a = decide(match);
        std::cout << match.t << ' ' << a.mx << ' ' << a.my << ' ' << a.act << ' ' << a.ax
                  << ' ' << a.ay << '\n' << std::flush;
    }
    return std::cin.eof() ? 0 : 1;
}
}
