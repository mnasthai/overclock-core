#include "sparring_navigation.hpp"

int main() {
    return bot::run([nav=sparring::Navigator{}](const bot::Match& m) mutable -> bot::Action {
        const auto& me=m.units[m.seat];
        const auto* target=bot::nearest_visible(m);
        if (!target) {
            auto move=nav.approach(m,m.cols*m.cell/2,m.rows*m.cell/2);
            return nav.protect(m,{move.x,move.y,0,0,0});
        }
        const auto& other=*target;
        int dx=other.x-me.x, dy=other.y-me.y;
        bool chase=int64_t(dx)*dx+int64_t(dy)*dy>8000LL*8000;
        // Aim by sight with a repeatable angular error. Never lead a moving target.
        int spread=(m.t*17 % 31)-15;
        auto move=chase ? nav.approach(m,other.x,other.y) : sparring::Dir{};
        return nav.protect(m,{move.x,move.y,1,dx-dy*spread/100,dy+dx*spread/100});
    });
}
