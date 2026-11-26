#pragma once

#include "m1_engine.hpp"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace m1::io {

inline constexpr int step_wall_ms = 10;
inline constexpr int init_wall_ms = 1000;
inline constexpr int timeout_limit = 20;

template <class Integer>
bool read_integer(std::string_view text, Integer& value) {
    if (text.empty()) return false;
    if (text.front() == '+') {
        text.remove_prefix(1);
        if (text.empty() || text.front() == '-') return false;
    }
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

inline int require_integer(std::string_view text, const char* field) {
    int value = 0;
    if (!read_integer(text, value)) throw std::runtime_error(std::string("invalid ") + field);
    return value;
}

inline int meters_to_mm(std::string_view text) {
    const auto point = text.find('.');
    const auto whole = text.substr(0, point);
    int meters = 0;
    int fraction = 0;
    if (!read_integer(whole, meters) || meters < 0 || meters > 1000 || whole.front() == '-') {
        throw std::runtime_error("invalid spawn coordinate");
    }
    if (point != std::string_view::npos) {
        auto digits = text.substr(point + 1);
        if (digits.empty() || digits.size() > 3 || digits.find_first_not_of("0123456789") != std::string_view::npos ||
            !read_integer(digits, fraction)) {
            throw std::runtime_error("spawn coordinates require integer millimeter precision");
        }
        for (size_t place = digits.size(); place < 3; ++place) fraction *= 10;
    }
    return meters * 1000 + fraction;
}

inline std::vector<std::string> words(std::string_view text) {
    std::istringstream input{std::string(text)};
    input.imbue(std::locale::classic());
    std::vector<std::string> fields;
    for (std::string field; input >> field;) fields.push_back(std::move(field));
    return fields;
}

inline Map load_map(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open map: " + path.u8string());

    Map map;
    bool have_cell = false;
    bool have_modes = false;
    bool have_spawn = false;
    int cols = 0;
    int rows = 0;
    int line_number = 0;
    auto next_line = [&](std::string& line) {
        if (!std::getline(input, line)) return false;
        ++line_number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line_number == 1 && line.compare(0, 3, "\xef\xbb\xbf") == 0) line.erase(0, 3);
        return true;
    };
    auto read_grid = [&](std::vector<std::string>& grid, std::string_view legend) {
        for (int row = 0; row < rows; ++row) {
            std::string line;
            if (!next_line(line) || line.size() != static_cast<size_t>(cols) ||
                line.find_first_not_of(legend) != std::string::npos) {
                throw std::runtime_error("invalid grid row");
            }
            grid.push_back(std::move(line));
        }
    };

    try {
        for (std::string line; next_line(line);) {
            auto fields = words(line.substr(0, line.find("//")));
            if (fields.empty()) continue;
            const auto& key = fields.front();
            if (key == "NAME" && fields.size() == 2 && map.id.empty()) {
                map.id = fields[1];
            } else if (key == "CELL" && fields.size() == 2 && !have_cell) {
                map.cell = require_integer(fields[1], "CELL");
                have_cell = true;
            } else if (key == "MODES" && !have_modes && fields.size() >= 2 && fields.size() <= 3) {
                map.modes = 0;
                for (size_t i = 1; i < fields.size(); ++i) {
                    if (fields[i] != "0" && fields[i] != "1") throw std::runtime_error("unknown mode");
                    unsigned bit = 1u << (fields[i][0] - '0');
                    if (map.modes & bit) throw std::runtime_error("duplicate mode");
                    map.modes |= bit;
                }
                have_modes = true;
            } else if (key == "SPAWN" && fields.size() == 6 && fields[1] == "0" && !have_spawn) {
                for (int seat = 0; seat < 2; ++seat) {
                    map.spawn[seat] = {meters_to_mm(fields[2 + seat * 2]), meters_to_mm(fields[3 + seat * 2])};
                }
                have_spawn = true;
            } else if (key == "SPAWN" && fields.size() == 10 && fields[1] == "1" && map.ffa_spawn.empty()) {
                for (int seat = 0; seat < 4; ++seat)
                    map.ffa_spawn.push_back({meters_to_mm(fields[2+seat*2]), meters_to_mm(fields[3+seat*2])});
            } else if (key == "GRID" && fields.size() == 3 && map.grid.empty()) {
                cols = require_integer(fields[1], "grid width");
                rows = require_integer(fields[2], "grid height");
                if (cols <= 0 || rows <= 0 || cols > 512 || rows > 512) {
                    throw std::runtime_error("grid dimensions out of range");
                }
                read_grid(map.grid, ".#~\"*");
            } else if (key == "COLLAPSE" && fields.size() == 1 && !map.grid.empty() && map.waves.empty()) {
                read_grid(map.waves, ".012345");
            } else {
                throw std::runtime_error("invalid map record: " + key);
            }
        }
        if (map.id.empty() || !have_cell || !have_modes || ((map.modes & 1) && !have_spawn) ||
            ((map.modes & 2) && map.ffa_spawn.size() != 4) || map.grid.empty() || map.waves.empty() ||
            map.cell <= 0 || static_cast<int64_t>(map.cell) * std::max(cols, rows) > 1000000) {
            throw std::runtime_error("incomplete map header or invalid map size");
        }
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(path.u8string() + ":" + std::to_string(line_number) + ": " + error.what());
    }
    return map;
}

template<class Seats>
void check_spawns(const Map& map, const Seats& spawns) {
    const int width = static_cast<int>(map.grid.front().size()) * map.cell;
    const int height = static_cast<int>(map.grid.size()) * map.cell;
    for (const Vec spawn : spawns) {
        if (spawn.x < 0 || spawn.x >= width || spawn.y < 0 || spawn.y >= height) {
            throw std::runtime_error("spawn coordinate outside map");
        }
    }
}

inline void check_spawns(const Map& map) { check_spawns(map, map.spawn); }

inline bool parse_action(std::string_view line, int step, Action& action, bool core_actions=false) {
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    std::array<int, 6> fields{};
    for (int& field : fields) {
        const auto start = line.find_first_not_of(' ');
        if (start == std::string_view::npos) return false;
        line.remove_prefix(start);
        const auto end = line.find(' ');
        if (!read_integer(line.substr(0, end), field)) return false;
        line.remove_prefix(end == std::string_view::npos ? line.size() : end);
    }
    const int act=fields[3];
    const bool allowed=(act>=0 && act<=4) || (core_actions && (act==5 || (act>=10 && act<=15)));
    if (line.find_first_not_of(' ') != std::string_view::npos || fields[0] != step || !allowed) {
        return false;
    }
    for (int index : {1, 2, 4, 5}) {
        if (fields[index] < -1000000 || fields[index] > 1000000) return false;
    }
    action = {fields[1], fields[2], fields[3], fields[4], fields[5]};
    return true;
}

inline void write_cfg(std::ostream& out, const Map& map, const Config& config) {
    out << "CFG W=" << map.grid.front().size() * map.cell << " H=" << map.grid.size() * map.cell
        << " CELL=" << map.cell << " MAX_STEPS=" << config.max_steps << " SHRINK_START=" << config.shrink_start
        << " SHRINK_EVERY=" << config.shrink_every << " FOG_REVEAL_STEPS=" << config.fog_reveal_steps << '\n';
}

inline void write_map(std::ostream& out, const Map& map) {
    out << "MAP " << map.id << ' ' << map.grid.front().size() << ' ' << map.grid.size() << '\n';
    for (const auto& row : map.grid) out << row << '\n';
    out << "WAVE\n";
    for (const auto& row : map.waves) out << row << '\n';
}

inline void write_loadouts(std::ostream& out) {
    for (int seat = 0; seat < 2; ++seat) {
        out << "LOADOUT " << seat << " STD_FRAME STD_BOOSTER BALANCED_CHIP "
               "PULSE_BLADE NONE NONE 3 PULSE_RIFLE PULSE_RIFLE PULSE_RIFLE\n";
    }
}

inline std::string fixed_loadouts() {
    std::ostringstream out;
    write_loadouts(out);
    return out.str();
}

inline std::string bot_header(const Map& map, const Config& config, int seat, int count=2,
                              const std::string& loadouts=fixed_loadouts()) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "OVERCLOCK 1\n";
    write_cfg(out, map, config);
    out << "MODE " << (count == 4) << "\nSEAT " << seat << ' ' << count << ' ' << step_wall_ms << ' ' << init_wall_ms << '\n';
    write_map(out, map);
    out << loadouts;
    return out.str();
}

inline void write_replay_header(std::ostream& out, const Map& map, const Config& config, uint32_t seed,
                                const std::vector<std::string>& names, const std::vector<int>& max_ap,
                                std::string_view engine, const std::string& loadouts) {
    out << "SPELL-ARENA 1\nENGINE " << engine << "\nSEED " << seed << "\nMODE "
        << (names.size() == 4) << ' ' << names.size() << '\n';
    write_cfg(out, map, config);
    write_map(out, map);
    for (size_t seat = 0; seat < names.size(); ++seat) out << "PLAYER " << seat << ' ' << max_ap[seat] << ' ' << names[seat] << '\n';
    out << loadouts << "FRAMES\n";
}

inline void write_replay_header(std::ostream& out, const Map& map, const Config& config, uint32_t seed,
                                const std::array<std::string, 2>& names) {
    write_replay_header(out, map, config, seed, {names[0], names[1]}, {config.max_ap, config.max_ap},
                        "overclock-m1", fixed_loadouts());
}

inline void write_unit_fields(std::ostream& out, const Unit& unit) {
    out << unit.x << ' ' << unit.y << ' ' << unit.vx << ' ' << unit.vy << ' ' << unit.aimx << ' ' << unit.aimy
        << ' ' << unit.ap << ' ' << unit.attn << ' ' << unit.mode << ' ' << unit.ph << ' ' << unit.pc << ' '
        << unit.cast_cd << ' ' << unit.rech_cd << ' ' << unit.qb_cd << ' ' << unit.guard_cd << ' ' << unit.melee_cd
        << ' ' << unit.stagger_t << ' ' << unit.slow_t << ' ' << unit.guard_t << ' ' << unit.qb_iframe;
}

inline void write_entity(std::ostream& out, const Entity& entity) {
    out << entity.id << ' ' << entity.owner << ' ' << entity.kind << ' ' << entity.flags << ' ' << entity.x << ' '
        << entity.y << ' ' << entity.vx << ' ' << entity.vy << ' ' << entity.r << ' ' << entity.age << ' '
        << entity.dist_traveled << ' ' << entity.bounces_left << '\n';
}

inline void write_os_status(std::ostream& out,const Unit& u) {
    out << ' ' << u.group_mask << ' ' << u.break_left << ' ' << u.core_cd << ' ' << u.beacon_t
        << ' ' << u.reply_t << ' ' << u.siphon_left << ' ' << u.scan_t;
    for (int count:u.scan) out << ' ' << count;
}

template<class Frame>
void write_replay_frame(std::ostream& out, const Frame& frame) {
    out << "S " << frame.t << ' ' << frame.wave << ' ' << frame.entities.size() << ' ' << frame.events.size() << '\n';
    for (const auto& unit : frame.units) {
        out << "U " << unit.seat << ' ' << unit.alive << ' ';
        write_unit_fields(out, unit);
        out << ' ' << unit.seen_t << ' ' << unit.vis_mask;
        if constexpr (!std::is_same_v<Frame,Snapshot>) {
            for (int seen:unit.unit_seen_t) out << ' ' << seen;
            out << ' ' << unit.qb_chain_t << ' ' << unit.qb_stage;
            write_os_status(out,unit);
        }
        out << '\n';
    }
    for (const auto& entity : frame.entities) {
        out << "P ";
        write_entity(out, entity);
    }
    for (const auto& event : frame.events) {
        out << "E " << frame.t << ' ' << event.code << ' ' << event.actor << ' ' << event.target << ' '
            << event.entity_id << ' ' << event.x << ' ' << event.y << ' ' << event.dmg << ' ' << event.imp << ' '
            << event.aux << ' ' << event.flags << ' ' << event.source_id << '\n';
    }
}

template<class Engine>
std::string observe(const Engine& world, int seat) {
    const auto& frame = world.now();
    const int seen = frame.units[seat].seen_t;
    const auto& observed = world.at(seen);
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "OBS " << frame.t << ' ' << seen << ' ' << frame.wave << '\n';
    for (int subject = 0; subject < static_cast<int>(frame.units.size()); ++subject) {
        int sampled=subject==seat ? frame.t : seen;
        if constexpr (!std::is_same_v<Engine,World>) sampled=frame.units[seat].unit_seen_t[subject];
        const auto& unit=world.at(sampled).units[subject];
        const bool visible = unit.alive && (subject == seat || (unit.vis_mask & (1 << seat)));
        out << "P " << subject << ' ' << (visible ? 1 : unit.alive ? -1 : 0) << ' ' << visible << ' ';
        if (visible) write_unit_fields(out, unit);
        else out << "0 0 0 0 0 0 0 0 - 0 0 0 0 0 0 0 0 0 0 0";
        if constexpr (!std::is_same_v<Engine,World>) {
            out << ' ' << sampled << ' ' << (visible?unit.qb_chain_t:0) << ' ' << (visible?unit.qb_stage:0);
            if (subject==seat) write_os_status(out,unit);
            else out << " 0 0 0 0 0 0 0 0 0 0 0";
        }
        out << '\n';
    }

    std::vector<const Entity*> entities;
    for (const auto& entity : frame.entities) {
        if (entity.owner == seat) entities.push_back(&entity);
    }
    for (const auto& entity : observed.entities) {
        if (entity.owner != seat) entities.push_back(&entity);
    }
    std::sort(entities.begin(), entities.end(), [](const Entity* left, const Entity* right) { return left->id < right->id; });
    const auto& self=frame.units[seat];
    const auto contacts=std::count_if(self.recon_contacts.begin(),self.recon_contacts.end(),
        [](const ReconContact& contact){return contact.flags>=0;});
    out << "E " << entities.size()+contacts << '\n';
    for (const auto* entity : entities) write_entity(out, *entity);
    for (const auto& contact:self.recon_contacts) {
        if (contact.flags<0) continue;
        Entity sample;
        sample.id=2000000000+(contact.flags&3);
        sample.owner=seat;
        sample.kind="RECON_CONTACT";
        sample.flags=contact.flags;
        sample.x=contact.pos.x;
        sample.y=contact.pos.y;
        sample.r=0;
        sample.age=frame.t-self.scan_t;
        write_entity(out,sample);
    }
    return out.str();
}

}  // namespace m1::io
