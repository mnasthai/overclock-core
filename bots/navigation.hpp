#pragma once
#include "m1_bot.hpp"
#include "../core/m1_engine.hpp"
#include <algorithm>
#include <cstdint>

namespace navigation {
struct Dir { int x,y; };
constexpr Dir headings[] = {
    {1024,0},{946,392},{724,724},{392,946},{0,1024},{-392,946},{-724,724},{-946,392},
    {-1024,0},{-946,-392},{-724,-724},{-392,-946},{0,-1024},{392,-946},{724,-724},{946,-392}
};

inline int distance_mm(int dx, int dy) {
    return int(m1::isqrt(int64_t(dx)*dx+int64_t(dy)*dy));
}

inline bool floor_at(const bot::Match& m, int x, int y, int lookahead) {
    if (x<0 || y<0 || x>=m.cols*m.cell || y>=m.rows*m.cell) return false;
    char tile=m.terrain[y/m.cell][x/m.cell], wave=m.waves[y/m.cell][x/m.cell];
    if (tile=='~' || tile=='#') return false;
    return wave=='.' || (wave-'0'>m.wave && m.t+lookahead < m.shrink_start+(wave-'0')*m.shrink_every);
}

inline bool clear_segment(const bot::Match& m, int x0, int y0, int x1, int y1) {
    constexpr int radius=400;
    int samples=std::max(1,(std::max(std::abs(x1-x0),std::abs(y1-y0))+159)/160);
    for (int i=1; i<=samples; ++i) {
        int x=x0+int(int64_t(x1-x0)*i/samples), y=y0+int(int64_t(y1-y0)*i/samples);
        if (!floor_at(m,x,y,5)) return false;
        for (int row=std::max(0,(y-radius)/m.cell); row<=std::min(m.rows-1,(y+radius)/m.cell); ++row) {
            for (int col=std::max(0,(x-radius)/m.cell); col<=std::min(m.cols-1,(x+radius)/m.cell); ++col) {
                if (m.terrain[row][col]!='#') continue;
                char wave=m.waves[row][col];
                if (wave!='.' && wave-'0'<=m.wave) continue;
                int dx=x-std::clamp(x,col*m.cell,(col+1)*m.cell);
                int dy=y-std::clamp(y,row*m.cell,(row+1)*m.cell);
                if (dx*dx+dy*dy<radius*radius) return false;
            }
        }
    }
    return true;
}

inline bool clear_route(const bot::Match& m, Dir d, int length) {
    const auto& me=m.units[m.seat];
    return clear_segment(m,me.x,me.y,me.x+d.x*length/1024,me.y+d.y*length/1024);
}

inline Dir steer(const bot::Match& m, Dir desired) {
    Dir best{0,0};
    int64_t score=INT64_MIN;
    for (auto h : headings) {
        int64_t dot=int64_t(h.x)*desired.x+int64_t(h.y)*desired.y;
        if (dot>score && clear_route(m,h,1140)) {
            best=h;
            score=dot;
        }
    }
    return best;
}

inline Dir approach(const bot::Match& m, const bot::Unit& me, const bot::Unit& enemy) {
    int dx=enemy.x-me.x, dy=enemy.y-me.y;
    if (clear_segment(m,me.x,me.y,enemy.x,enemy.y)) return {dx,dy};
    // Look for a visible corner to round before committing to a locked boost.
    int best=INT32_MAX;
    Dir waypoint{};
    int left=std::max(0,std::min(me.x,enemy.x)/m.cell-4);
    int right=std::min(m.cols-1,std::max(me.x,enemy.x)/m.cell+4);
    int top=std::max(0,std::min(me.y,enemy.y)/m.cell-4);
    int bottom=std::min(m.rows-1,std::max(me.y,enemy.y)/m.cell+4);
    for (int row=top; row<=bottom; ++row) {
        for (int col=left; col<=right; ++col) {
            int x=col*m.cell+m.cell/2, y=row*m.cell+m.cell/2;
            int cost=distance_mm(x-me.x,y-me.y)+distance_mm(enemy.x-x,enemy.y-y);
            if (cost>=best || !clear_segment(m,me.x,me.y,x,y) || !clear_segment(m,x,y,enemy.x,enemy.y)) continue;
            best=cost;
            waypoint={x-me.x,y-me.y};
        }
    }
    if (best==INT32_MAX) return steer(m,{dx,dy});
    return waypoint;
}

} // namespace navigation
