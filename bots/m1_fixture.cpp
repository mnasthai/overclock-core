#include "m1_bot.hpp"

int main() {
    return bot::run([](const bot::Match& m) -> bot::Action {
        if (m.seat!=0) return {};
        // Five three-round bursts, then the approach and blade from Spec §6.2.
        if (m.t<=112 && m.t%26<=8 && (m.t%26)%4==0)
            return {m.t==0 ? 1 : 0, 0, 1, 1, 0};
        if (m.t==115) return {0,0,3,1,0};
        if (m.t==120) return {0,0,2,1,0};
        return {};
    });
}
