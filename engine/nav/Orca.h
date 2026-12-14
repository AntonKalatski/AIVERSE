#pragma once
#include "engine/core/Fixed.h"
#include <cstddef>
#include <vector>

namespace aiverse::nav {

// ORCA local avoidance (SPATIUM stage 46): optimal reciprocal collision
// avoidance after RVO2 (van den Berg et al.), in deterministic fixed point.
// Moved verbatim from the map grid's movement code (engine/game/Avoidance.cpp), which
// now calls it; results are bit-identical to the previous private copy.
//
//  - orcaAgentLine: the half-plane of velocities for agent A that avoids B
//    within the time horizon (1/invTimeHorizon), or resolves an overlap within
//    one step (1/invDt). `responsibility` is A's share (1/2 reciprocal, 1 for
//    static or non-reacting obstacles).
//  - orcaLinearProgram2/3: RVO2's 2D linear program. lp2 returns the index of
//    the first line it failed on (lines.size() on success); lp3 then minimises
//    the largest violation from there.
//  - orcaSolve: lp2 + lp3 fallback, the velocity closest to `preferred` with
//    |v| <= maxSpeed that satisfies all lines (or violates them least).
// The GPU twin (GpuOrca.h) runs the same fixed-point arithmetic per agent.
struct OrcaLine {Vec2 point,dir;};

namespace orca_detail {
inline const Real kEps=fromQ16(16);
inline const Real kHalf=Real::fromRatio(1,2);
} // namespace orca_detail

inline Real orcaDet(Vec2 a,Vec2 b){return a.x*b.y-a.y*b.x;}
inline Vec2 orcaNormalize(Vec2 v){Real l=v.length();return l > Real{}?v/l:Vec2{};}

inline bool orcaLinearProgram1(const std::vector<OrcaLine>& lines,size_t i,Real radius,Vec2 opt,bool dirOpt,Vec2& result){
    using orca_detail::kEps;
    const OrcaLine& L=lines[i];
    Real dot=L.point.dot(L.dir);
    Real disc=dot*dot+radius*radius-L.point.lengthSq();
    if(disc < Real{})return false;
    Real sq=fxSqrt(disc);
    Real tLeft=-dot-sq,tRight=-dot+sq;
    for(size_t j=0;j<i;++j){
        Real den=orcaDet(L.dir,lines[j].dir);
        Real num=orcaDet(lines[j].dir,L.point-lines[j].point);
        if(fxAbs(den)<=kEps){
            if(num < Real{})return false;
            continue;
        }
        Real t=num/den;
        if(den >= Real{})tRight=fxMin(tRight,t);else tLeft=fxMax(tLeft,t);
        if(tLeft>tRight)return false;
    }
    if(dirOpt)result=L.point+L.dir*(opt.dot(L.dir) > Real{}?tRight:tLeft);
    else result=L.point+L.dir*fxClamp(L.dir.dot(opt-L.point),tLeft,tRight);
    return true;
}

inline size_t orcaLinearProgram2(const std::vector<OrcaLine>& lines,Real radius,Vec2 opt,bool dirOpt,Vec2& result){
    if(dirOpt)result=opt*radius;
    else if(opt.lengthSq()>radius*radius)result=orcaNormalize(opt)*radius;
    else result=opt;
    for(size_t i=0;i<lines.size();++i){
        if(orcaDet(lines[i].dir,lines[i].point-result) > Real{}){
            Vec2 keep=result;
            if(!orcaLinearProgram1(lines,i,radius,opt,dirOpt,result)){result=keep;return i;}
        }
    }
    return lines.size();
}

inline void orcaLinearProgram3(const std::vector<OrcaLine>& lines,size_t begin,Real radius,Vec2& result){
    using orca_detail::kEps;
    Real distance{};
    for(size_t i=begin;i<lines.size();++i){
        if(orcaDet(lines[i].dir,lines[i].point-result)<=distance)continue;
        std::vector<OrcaLine> proj;
        for(size_t j=0;j<i;++j){
            OrcaLine l;
            Real d=orcaDet(lines[i].dir,lines[j].dir);
            if(fxAbs(d)<=kEps){
                if(lines[i].dir.dot(lines[j].dir) > Real{})continue;
                l.point=(lines[i].point+lines[j].point)*orca_detail::kHalf;
            }else{
                l.point=lines[i].point+lines[i].dir*(orcaDet(lines[j].dir,lines[i].point-lines[j].point)/d);
            }
            l.dir=orcaNormalize(lines[j].dir-lines[i].dir);
            proj.push_back(l);
        }
        Vec2 keep=result;
        if(orcaLinearProgram2(proj,radius,Vec2{-lines[i].dir.y,lines[i].dir.x},true,result)<proj.size())result=keep;
        distance=orcaDet(lines[i].dir,lines[i].point-result);
    }
}

// ORCA half-plane for agent A against B (RVO2 computeNewVelocity, agent part).
inline OrcaLine orcaAgentLine(Vec2 pa,Vec2 va,Real ra,Vec2 pb,Vec2 vb,Real rb,Real invTH,Real invDt,Real responsibility){
    Vec2 relPos=pb-pa,relVel=va-vb;
    Real distSq=relPos.lengthSq(),r=ra+rb,rSq=r*r;
    OrcaLine line;
    Vec2 u;
    if(distSq>rSq){
        Vec2 w=relVel-relPos*invTH;
        Real wLenSq=w.lengthSq(),dot1=w.dot(relPos);
        if(dot1 < Real{}&&dot1*dot1>rSq*wLenSq){
            Real wLen=fxSqrt(wLenSq);
            Vec2 unitW=wLen > Real{}?w/wLen:Vec2{Real::fromInt(1),Real{}};
            line.dir={unitW.y,-unitW.x};
            u=unitW*(r*invTH-wLen);
        }else{
            Real leg=fxSqrt(distSq-rSq);
            if(orcaDet(relPos,w) > Real{})line.dir=Vec2{relPos.x*leg-relPos.y*r,relPos.x*r+relPos.y*leg}/distSq;
            else line.dir=Vec2{-(relPos.x*leg+relPos.y*r),-(-relPos.x*r+relPos.y*leg)}/distSq;
            Real dot2=relVel.dot(line.dir);
            u=line.dir*dot2-relVel;
        }
    }else{
        // already overlapping: resolve within one time step
        Vec2 w=relVel-relPos*invDt;
        Real wLen=w.length();
        Vec2 unitW=wLen > Real{}?w/wLen:Vec2{Real::fromInt(1),Real{}};
        line.dir={unitW.y,-unitW.x};
        u=unitW*(r*invDt-wLen);
    }
    line.point=va+u*responsibility;
    return line;
}

inline Vec2 orcaSolve(const std::vector<OrcaLine>& lines,Real maxSpeed,Vec2 preferred){
    Vec2 res;
    const size_t fail=orcaLinearProgram2(lines,maxSpeed,preferred,false,res);
    if(fail<lines.size())orcaLinearProgram3(lines,fail,maxSpeed,res);
    return res;
}

} // namespace aiverse::nav
