#include "../bots/m1_bot.hpp"

#include <cassert>

namespace {
const std::string standard =
    "LOADOUT 0 STD_FRAME STD_BOOSTER BALANCED_CHIP PULSE_BLADE NONE NONE 3 PULSE_RIFLE PULSE_RIFLE PULSE_RIFLE";
const std::string alternate =
    "LOADOUT 1 LIGHT_FRAME ASSAULT_BOOSTER NEURAL_CHIP PILE_BUNKER DIRECT_BOOST KV_COMPRESS 6 "
    "HIGH_IMPACT SHOTGUN_PELLET PULSE_RIFLE EMPTY MISSILE EMPTY";
const std::string original0 = "LOADOUT 0 PULSE_BLADE NONE NONE 3 PULSE_RIFLE PULSE_RIFLE PULSE_RIFLE";
const std::string original1 = "LOADOUT 1 PULSE_BLADE NONE NONE 3 PULSE_RIFLE PULSE_RIFLE PULSE_RIFLE";

bool read_header(bot::Match& match, const std::string& seat0, const std::string& seat1) {
    std::istringstream input(
        "OVERCLOCK 1\r\n"
        "CFG W=1000 H=500 CELL=500 MAX_STEPS=2 SHRINK_START=480 SHRINK_EVERY=80 FOG_REVEAL_STEPS=6\r\n"
        "MODE 0\r\nSEAT 1 2 10 1000\r\nMAP fixture 2 1\r\n..\r\nWAVE\r\n..\r\n" +
        seat0 + "\r\n" + seat1 + "\r\n");
    auto* original = std::cin.rdbuf(input.rdbuf());
    const bool valid = bot::header(match);
    std::cin.rdbuf(original);
    return valid;
}
}  // namespace

int main() {
    bot::Match match;
    assert(read_header(match, standard, alternate));
    assert(match.seat == 1);
    assert(match.loadouts.size()==2);
    const auto& other = match.loadouts[0];
    const auto& own = match.loadouts[1];
    assert(other.frame_id == "STD_FRAME" && other.booster_id == "STD_BOOSTER" && other.chip_id == "BALANCED_CHIP");
    assert(other.melee_id == "PULSE_BLADE" && other.os[0] == "NONE" && other.os[1] == "NONE" && other.cap == 3);
    assert((other.slots == std::vector<std::string>{"PULSE_RIFLE", "PULSE_RIFLE", "PULSE_RIFLE"}));
    assert(own.frame_id == "LIGHT_FRAME" && own.booster_id == "ASSAULT_BOOSTER" && own.chip_id == "NEURAL_CHIP");
    assert(own.melee_id == "PILE_BUNKER" && own.os[0] == "DIRECT_BOOST" && own.os[1] == "KV_COMPRESS" && own.cap == 6);
    assert((own.slots == std::vector<std::string>{"HIGH_IMPACT", "SHOTGUN_PELLET", "PULSE_RIFLE", "EMPTY", "MISSILE", "EMPTY"}));

    bot::Match historical;
    assert(read_header(historical, original0, original1));
    for (const auto& loadout : historical.loadouts) {
        assert(loadout.frame_id == other.frame_id && loadout.booster_id == other.booster_id && loadout.chip_id == other.chip_id);
        assert(loadout.melee_id == other.melee_id && loadout.os == other.os && loadout.cap == other.cap && loadout.slots == other.slots);
    }

    const std::array<std::string, 9> invalid_seat0{
        alternate,  // Seat 1 must follow seat 0.
        standard + " PULSE_RIFLE",
        "LOADOUT 0 STD_FRAME STD_BOOSTER BALANCED_CHIP PULSE_BLADE NONE NONE 3 PULSE_RIFLE PULSE_RIFLE",
        "LOADOUT 0 STD_FRAME STD_BOOSTER BALANCED_CHIP PULSE_BLADE NONE NONE 2 PULSE_RIFLE PULSE_RIFLE",
        "LOADOUT 0 STD_FRAME STD_BOOSTER BALANCED_CHIP PULSE_BLADE NONE NONE 7 PULSE_RIFLE EMPTY EMPTY EMPTY EMPTY EMPTY EMPTY",
        "LOADOUT 0 STD_FRAME STD_BOOSTER BALANCED_CHIP PULSE_BLADE NONE NONE 3x PULSE_RIFLE EMPTY EMPTY",
        "LOADOUT 0 STD_BOOSTER STD_FRAME BALANCED_CHIP PULSE_BLADE NONE NONE 3 PULSE_RIFLE EMPTY EMPTY",
        "LOADOUT 0 STD_FRAME STD_BOOSTER BALANCED_CHIP PULSE_BLADE NONE 3 PULSE_RIFLE EMPTY EMPTY",
        "LOADOUT 0 PULSE_BLADE NONE NONE 4 PULSE_RIFLE EMPTY EMPTY EMPTY",
    };
    for (const auto& invalid : invalid_seat0) {
        bot::Match rejected;
        assert(!read_header(rejected, invalid, alternate));
    }
    bot::Match mixed, inverted_mix, repeated;
    assert(!read_header(mixed, standard, original1));
    assert(!read_header(inverted_mix, original0, alternate));
    assert(!read_header(repeated, standard, standard));
}
