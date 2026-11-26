#include "m1_bot.hpp"
#include <algorithm>
#include <cstdlib>

// This callback is called once per observation. Replace it with your strategy.
// The SDK reads stdin and prints/flushed exactly one action per tick. Any
// diagnostics from your strategy belong on stderr, never on stdout.
bot::Action decide(const bot::Match& match) {
    const auto& self = match.units[match.seat];
    if (self.alive != 1 || self.mode != "FREE") return {};

    const auto* enemy = bot::nearest_visible(match);
    // Enemy coordinates can be stale. match.t - enemy->seen_t is their age.
    const int target_x = enemy ? enemy->x : match.cols * match.cell / 2;
    const int target_y = enemy ? enemy->y : match.rows * match.cell / 2;
    const int dx = target_x - self.x;
    const int dy = target_y - self.y;
    const long long distance_squared = 1LL * dx * dx + 1LL * dy * dy;
    if (enemy && distance_squared <= 6000LL * 6000) {
        // The issued pulse costs 6 attention and needs a 10-point reserve.
        const bool ready = self.cast_cd == 0 && self.rech_cd == 0 && self.attn >= 16;
        return {0, 0, ready ? 1 : 0, dx, dy};
    }

    // A single look ahead keeps the demonstration from steering straight into
    // a gap. It doesn't find alternate routes or predict the next collapse.
    const int longest_axis = std::max(std::abs(dx), std::abs(dy));
    if (longest_axis == 0) return {};
    const int ahead_x = self.x + 700 * dx / longest_axis;
    const int ahead_y = self.y + 700 * dy / longest_axis;
    if (ahead_x < 0 || ahead_y < 0 ||
        ahead_x >= match.cols * match.cell || ahead_y >= match.rows * match.cell) {
        return {0, 0, 0, dx, dy};
    }
    const int col = ahead_x / match.cell;
    const int row = ahead_y / match.cell;
    const char collapse = match.waves[row][col];
    if (match.terrain[row][col] == '~' || (collapse != '.' && collapse - '0' <= match.wave)) {
        return {0, 0, 0, dx, dy};
    }
    return {dx, dy, 0, dx, dy};
}

int main() {
    return bot::run(decide);
}
