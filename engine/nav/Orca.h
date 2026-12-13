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
inline const Fixed kEps=Fixed::fromRaw(16);
inline const Fixed kHalf=Fixed::fromRatio(1,2);
} // namespace orca_detail

inline Fixed orcaDet(Vec2 a,Vec2 b){return a.x*b.y-a.y*b.x;}
inline Vec2 orcaNormalize(Vec2 v){Fixed l=v.length();return l.raw>0?v/l:Vec2{};}

inline bool orcaLinearProgram1(const std::vector<OrcaLine>& lines,size_t i,Fixed radius,Vec2 opt,bool dirOpt,Vec2& result){
    using orca_detail::kEps;
    const OrcaLine& L=lines[i];
    Fixed dot=L.point.dot(L.dir);
    Fixed disc=dot*dot+radius*radius-L.point.lengthSq();
    if(disc.raw<0)return false;
    Fixed sq=fxSqrt(disc);
    Fixed tLeft=-dot-sq,tRight=-dot+sq;
    for(size_t j=0;j<i;++j){
        Fixed den=orcaDet(L.dir,lines[j].dir);
        Fixed num=orcaDet(lines[j].dir,L.point-lines[j].point);
        if(fxAbs(den)<=kEps){
            if(num.raw<0)return false;
            continue;
        }
        Fixed t=num/den;
        if(den.raw>=0)tRight=fxMin(tRight,t);else tLeft=fxMax(tLeft,t);
        if(tLeft>tRight)return false;
    }
    if(dirOpt)result=L.point+L.dir*(opt.dot(L.dir).raw>0?tRight:tLeft);
    else result=L.point+L.dir*fxClamp(L.dir.dot(opt-L.point),tLeft,tRight);
    return true;
}

inline size_t orcaLinearProgram2(const std::vector<OrcaLine>& lines,Fixed radius,Vec2 opt,bool dirOpt,Vec2& result){
    if(dirOpt)result=opt*radius;
    else if(opt.lengthSq()>radius*radius)result=orcaNormalize(opt)*radius;
    else result=opt;
    for(size_t i=0;i<lines.size();++i){
        if(orcaDet(lines[i].dir,lines[i].point-result).raw>0){
            Vec2 keep=result;
            if(!orcaLinearProgram1(lines,i,radius,opt,dirOpt,result)){result=keep;return i;}
        }
    }
    return lines.size();
}

inline void orcaLinearProgram3(const std::vector<OrcaLine>& lines,size_t begin,Fixed radius,Vec2& result){
    using orca_detail::kEps;
    Fixed distance{};
    for(size_t i=begin;i<lines.size();++i){
        if(orcaDet(lines[i].dir,lines[i].point-result)<=distance)continue;
        std::vector<OrcaLine> proj;
        for(size_t j=0;j<i;++j){
            OrcaLine l;
            Fixed d=orcaDet(lines[i].dir,lines[j].dir);
            if(fxAbs(d)<=kEps){
                if(lines[i].dir.dot(lines[j].dir).raw>0)continue;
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
inline OrcaLine orcaAgentLine(Vec2 pa,Vec2 va,Fixed ra,Vec2 pb,Vec2 vb,Fixed rb,Fixed invTH,Fixed invDt,Fixed responsibility){
    Vec2 relPos=pb-pa,relVel=va-vb;
    Fixed distSq=relPos.lengthSq(),r=ra+rb,rSq=r*r;
    OrcaLine line;
    Vec2 u;
    if(distSq>rSq){
        Vec2 w=relVel-relPos*invTH;
        Fixed wLenSq=w.lengthSq(),dot1=w.dot(relPos);
        if(dot1.raw<0&&dot1*dot1>rSq*wLenSq){
            Fixed wLen=fxSqrt(wLenSq);
            Vec2 unitW=wLen.raw>0?w/wLen:Vec2{Fixed::fromInt(1),Fixed{}};
            line.dir={unitW.y,-unitW.x};
            u=unitW*(r*invTH-wLen);
        }else{
            Fixed leg=fxSqrt(distSq-rSq);
            if(orcaDet(relPos,w).raw>0)line.dir=Vec2{relPos.x*leg-relPos.y*r,relPos.x*r+relPos.y*leg}/distSq;
            else line.dir=Vec2{-(relPos.x*leg+relPos.y*r),-(-relPos.x*r+relPos.y*leg)}/distSq;
            Fixed dot2=relVel.dot(line.dir);
            u=line.dir*dot2-relVel;
        }
    }else{
        // already overlapping: resolve within one time step
        Vec2 w=relVel-relPos*invDt;
        Fixed wLen=w.length();
        Vec2 unitW=wLen.raw>0?w/wLen:Vec2{Fixed::fromInt(1),Fixed{}};
        line.dir={unitW.y,-unitW.x};
        u=unitW*(r*invDt-wLen);
    }
    line.point=va+u*responsibility;
    return line;
}

inline Vec2 orcaSolve(const std::vector<OrcaLine>& lines,Fixed maxSpeed,Vec2 preferred){
    Vec2 res;
    const size_t fail=orcaLinearProgram2(lines,maxSpeed,preferred,false,res);
    if(fail<lines.size())orcaLinearProgram3(lines,fail,maxSpeed,res);
    return res;
}

} // namespace aiverse::nav
