#include "navigation.hpp"

namespace {
using namespace navigation;

bot::Action decide(const bot::Match& m) {
    const auto& me=m.units[m.seat];
    const auto* target=bot::nearest_visible(m);
    int cx=m.cols*m.cell/2-me.x, cy=m.rows*m.cell/2-me.y;
    if (me.mode!="FREE") return {};
    if (!target) {
        auto path=steer(m,{cx,cy});
        return {path.x,path.y,0,cx,cy};
    }
    const auto& enemy=*target;
    int dx=enemy.x-me.x, dy=enemy.y-me.y;
    int dist=std::max(1,distance_mm(dx,dy));
    int lead=std::min(10,m.t-m.seen+dist/1050);
    int ax=dx+enemy.vx*lead, ay=dy+enemy.vy*lead;
    Dir toward{dx*1024/dist,dy*1024/dist};
    if (enemy.mode=="STAGGER") {
        if (dist<=2350 && !me.melee_cd) return {0,0,2,dx,dy};
        auto path=approach(m,me,enemy);
        if (!me.qb_cd && distance_mm(path.x,path.y)>=2400) return {0,0,3,path.x,path.y};
        return {path.x,path.y,1,dx,dy};
    }
    // Close to 5.5 m, then strafe across the firing line while correcting range.
    int radial=std::clamp(dist-5500,-1600,1600);
    int tangent=dist>7300 ? 160 : 1400;
    Dir desired{(toward.x*radial-toward.y*tangent)/1024,
                (toward.y*radial+toward.x*tangent)/1024};
    if (!floor_at(m,me.x,me.y,30)) desired={cx,cy};
    auto path=steer(m,desired);
    return {path.x,path.y,dist<=9000 ? 1 : 0,ax,ay};
}
}

int main() { return bot::run(decide); }
