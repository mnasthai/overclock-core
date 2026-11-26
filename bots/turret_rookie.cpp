#include "m1_bot.hpp"
#include <cstdint>

int main() {
    return bot::run([](const bot::Match& m) -> bot::Action {
        const auto& me=m.units[m.seat];
        const auto* target=bot::nearest_visible(m);
        if (!target) return {0,0,1,0,0};
        const auto& other=*target;
        int dx=other.x-me.x, dy=other.y-me.y;
        bool chase=int64_t(dx)*dx+int64_t(dy)*dy>8000LL*8000;
        // Aim by sight with a repeatable angular error. Never lead a moving target.
        int spread=(m.t*17 % 31)-15;
        return {chase ? dx : 0, chase ? dy : 0, 1, dx-dy*spread/100, dy+dx*spread/100};
    });
}
