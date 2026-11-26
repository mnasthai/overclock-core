#pragma once

#include "m1_engine.hpp"
#include <limits>

namespace m2::ballistics {

using m1::Vec;
using m1::I64;
using m1::geometry::Time;

inline int sine(int degrees) {
    // One quadrant, scaled by 10,000. No platform trigonometry in simulation.
    static constexpr int quadrant[] = {
        0,175,349,523,698,872,1045,1219,1392,1564,1736,1908,2079,2250,2419,
        2588,2756,2924,3090,3256,3420,3584,3746,3907,4067,4226,4384,4540,4695,
        4848,5000,5150,5299,5446,5592,5736,5878,6018,6157,6293,6428,6561,
        6691,6820,6947,7071,7193,7314,7431,7547,7660,7771,7880,7986,8090,
        8192,8290,8387,8480,8572,8660,8746,8829,8910,8988,9063,9135,9205,
        9272,9336,9397,9455,9511,9563,9613,9659,9703,9744,9781,9816,9848,
        9877,9903,9925,9945,9962,9976,9986,9994,9998,10000
    };
    degrees=(degrees%360+360)%360;
    const int sign=degrees>=180 ? -1 : 1;
    degrees%=180;
    return sign*quadrant[std::min(degrees,180-degrees)];
}

inline Vec rotate(Vec v,int degrees) {
    if (!degrees) return v;
    const int c=sine(90+degrees), s=sine(degrees);
    return {int((I64(v.x)*c-I64(v.y)*s)/10000),int((I64(v.x)*s+I64(v.y)*c)/10000)};
}

inline Vec steer(Vec velocity,Vec target,int degrees,int speed) {
    if (!m1::dot(target,target)) return velocity;
    const Vec desired=m1::direction(target), heading=m1::direction(velocity);
    const I64 cross=I64(heading.x)*desired.y-I64(heading.y)*desired.x;
    const I64 forward=m1::dot(heading,desired);
    if (forward>=0 && std::abs(cross)*sine(90-degrees)<=forward*sine(degrees))
        return m1::scale(desired,speed,1024);
    return m1::scale(m1::direction(rotate(heading,cross<0 ? -degrees : degrees)),speed,1024);
}

inline int length(Vec v) {
    if (!v.x || !v.y) return std::abs(v.x)+std::abs(v.y);
    return int(m1::isqrt(m1::dot(v,v)));
}

inline int length256(Vec v) {
    if (!v.x || !v.y) return 256*(std::abs(v.x)+std::abs(v.y));
    return int(m1::isqrt(m1::dot(v,v)*65536));
}

inline Vec perpendicular(Vec v) { return {-v.y,v.x}; }

inline Vec reflected(Vec velocity,Vec normal) {
    const I64 nn=m1::dot(normal,normal);
    return nn ? velocity-m1::scale(normal,2*m1::dot(velocity,normal),nn) : m1::scale(velocity,-1,1);
}

// A prism is a 2.5 m segment perpendicular to its deployment direction.
inline Vec prism_local(Vec relative,Vec normal) {
    return {int(m1::dot(relative,normal)/1024),int(m1::dot(relative,perpendicular(normal))/1024)};
}
inline Vec prism_normal(Vec relative,Vec heading,Vec velocity) {
    const Vec local=prism_local(relative,heading);
    const int beyond=local.y-std::clamp(local.y,-1250,1250);
    if (!beyond) {
        const bool positive=local.x ? local.x>0 : m1::dot(velocity,heading)<0;
        return positive ? heading : m1::scale(heading,-1,1);
    }
    return m1::scale(heading,local.x,1024)+m1::scale(perpendicular(heading),beyond,1024);
}

inline Vec box_normal(Vec contact,int x,int y,int cell,Vec velocity) {
    const Vec nearest{std::clamp(contact.x,x,x+cell),std::clamp(contact.y,y,y+cell)};
    Vec normal=contact-nearest;
    if (normal.x || normal.y) return normal;
    // A trigger child may be born overlapping the tile. Pick its nearest face.
    const std::array<int,4> sides{contact.x-x,x+cell-contact.x,contact.y-y,y+cell-contact.y};
    const int minimum=*std::min_element(sides.begin(),sides.end());
    constexpr std::array<Vec,4> normals{Vec{-1,0},Vec{1,0},Vec{0,-1},Vec{0,1}};
    int best=0;
    for (int i=0;i<4;++i)
        if (sides[i]==minimum && (sides[best]!=minimum || m1::dot(normals[i],velocity)<m1::dot(normals[best],velocity)))
            best=i;
    return normals[best];
}

enum class Surface { boundary, wall, prism, shield, body, drone };
struct Contact {
    Time time{};
    Surface surface=Surface::boundary;
    int object=-1;
    Vec normal{};
    void consider(Time t,Surface kind,int id,Vec n={}) {
        if (!t.valid()) return;
        if (t.before(time) || (t.equal(time) && std::tie(kind,id)<std::tie(surface,object)))
            *this={t,kind,id,n};
    }
};

inline void terrain_contact(const m1::Map& map,int wave,Vec pos,Vec motion,int radius,Contact& hit) {
    const int cell=map.cell, width=map.cols()*cell, height=map.rows()*cell;
    const Vec end=pos+motion;
    if (pos.x<0 || pos.y<0 || pos.x>=width || pos.y>=height) hit.consider({0,1},Surface::boundary,-1);
    if (end.x<0) hit.consider({pos.x,-motion.x},Surface::boundary,-1);
    if (end.y<0) hit.consider({pos.y,-motion.y},Surface::boundary,-1);
    if (end.x>=width) hit.consider({width-pos.x,motion.x},Surface::boundary,-1);
    if (end.y>=height) hit.consider({height-pos.y,motion.y},Surface::boundary,-1);
    const int left=std::max(0,m1::geometry::floor_div(std::min(pos.x,end.x)-radius-1,cell));
    const int right=std::min(map.cols()-1,m1::geometry::floor_div(std::max(pos.x,end.x)+radius,cell));
    const int top=std::max(0,m1::geometry::floor_div(std::min(pos.y,end.y)-radius-1,cell));
    const int bottom=std::min(map.rows()-1,m1::geometry::floor_div(std::max(pos.y,end.y)+radius,cell));
    for (int row=top;row<=bottom;++row) for (int col=left;col<=right;++col) {
        if (map.tile(col,row,wave)!='#') continue;
        const int x=col*cell, y=row*cell;
        const Time t=m1::geometry::box(pos,motion,radius,x,y,x+cell,y+cell);
        if (!t.valid()) continue;
        const Vec normal=box_normal(pos+m1::scale(motion,t.n,t.d),x,y,cell,motion);
        if (t.n || m1::dot(motion,normal)<0) hit.consider(t,Surface::wall,row*map.cols()+col,normal);
    }
}

} // namespace m2::ballistics
