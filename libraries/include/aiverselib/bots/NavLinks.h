#pragma once
// nav-links: off-mesh links on top of any navigation mesh (engine/nav, bots/NavMesh.h, voxel paths): jumps, drops,
// ladders, climbs, doors and teleports with costs, one-way or two-way use and enable/disable at runtime. planWithLinks
// combines the owner's walking query (mesh distance between two points, or nothing when unreachable) with link edges
// in one deterministic Dijkstra (cost, then node index) and returns legs: walk to a point / traverse a link.
// stepLinkTraversal moves an agent along a link tick by tick (jump arcs, ladder and door timing, waiting at closed
// doors). generateCover samples cover spots around box obstacles for RangedBot (map GeneratedCover to
// bots::CoverCandidate). Fixed math; persistence of LinkTraversal: mechanics::save/load record kind 201.
#include <engine/mechanics/PolicyCommon.h>
#include "engine/world/SpatialWorld.h"
#include "engine/nav/OffMeshLinks.h"
namespace aiverse::lib::bots {
using namespace aiverse::lib::mechanics;
// Moved to the NAV library (engine/nav/OffMeshLinks.h); the names stay available here.
using nav::LinkKind;using nav::NavLink;using nav::NavLinkSet;using nav::kMaxNavLinks;using nav::valid;using nav::linkCost;
using nav::LegKind;using nav::PathLeg;using nav::LinkPath;using nav::planWithLinks;
using nav::LinkTraversal;using nav::LinkTraversalStep;using nav::beginLink;using nav::stepLinkTraversal;using nav::io;using nav::stateKind;

// ---- Cover spots around box obstacles.
struct CoverGenConfig {Fixed agentRadius=Fixed::fromRatio(2,5),spacing=Fixed::fromRatio(3,2),crouchHeight=1_fx,standHeight=Fixed::fromRatio(17,10);
    int64_t halfMilli=500,fullMilli=1000;std::size_t maxSpots=4096;};
struct GeneratedCover {int64_t id=0,box=0;Vec3 position{},normal{};int64_t protectionMilli=0;};
inline bool pointInBox(const world::Bounds& b,Vec3 p,Fixed pad){return p.x>b.min.x-pad&&p.x<b.max.x+pad&&p.z>b.min.z-pad&&p.z<b.max.z+pad&&p.y>=b.min.y&&p.y<b.max.y;}
// standable(point) -> bool: owner check that the spot is on walkable ground (e.g. navmesh polygon lookup). Boxes are indexed from 1.
template<class Standable> std::vector<GeneratedCover> generateCover(std::span<const world::Bounds> boxes,const CoverGenConfig& c,Standable&& standable){
    std::vector<GeneratedCover> out;if(c.agentRadius<=Fixed{}||c.spacing<=Fixed{}||c.crouchHeight<=Fixed{}||c.standHeight<c.crouchHeight)return out;
    int64_t next=1;
    for(std::size_t bi=0;bi<boxes.size();++bi){const auto& b=boxes[bi];auto h=b.max.y-b.min.y;
        if(h<c.crouchHeight*Fixed::fromRatio(3,5))continue;int64_t prot=h>=c.standHeight?c.fullMilli:c.halfMilli;
        struct Side {Vec3 a,b,n;};
        Side sides[4]={{{b.min.x,b.min.y,b.min.z-c.agentRadius},{b.max.x,b.min.y,b.min.z-c.agentRadius},{{},{},-1_fx}},
                       {{b.min.x,b.min.y,b.max.z+c.agentRadius},{b.max.x,b.min.y,b.max.z+c.agentRadius},{{},{},1_fx}},
                       {{b.min.x-c.agentRadius,b.min.y,b.min.z},{b.min.x-c.agentRadius,b.min.y,b.max.z},{-1_fx,{},{}}},
                       {{b.max.x+c.agentRadius,b.min.y,b.min.z},{b.max.x+c.agentRadius,b.min.y,b.max.z},{1_fx,{},{}}}};
        for(auto& s:sides){auto len=(s.b-s.a).length();int64_t count=std::max<int64_t>(1,(len/c.spacing).toInt());
            for(int64_t i=0;i<count;++i){auto f=Fixed::fromRatio(2*i+1,2*count);Vec3 p=s.a+(s.b-s.a)*f;
                bool blocked=false;for(std::size_t o=0;o<boxes.size()&&!blocked;++o)if(o!=bi&&pointInBox(boxes[o],p+Vec3{{},Fixed::fromRatio(1,10),{}},c.agentRadius/2))blocked=true;
                if(blocked||!standable(p))continue;if(out.size()>=c.maxSpots)return out;
                out.push_back({next++,int64_t(bi+1),p,s.n,prot});}}
    }
    return out;
}
}
