#include <aiverselib/modeling/Modeling.h>
#include <aiverselib/modeling/SdfField.h>
#include "engine/bake/MeshDistanceGrid.h"
#include "engine/world/TerraWeaveCavernsMesh.h"
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>

namespace aiverse::modeling {
namespace {
int integer(const Json& value, int fallback, int min, int max, const char* label) {
    if (value.isNull()) return fallback;
    const double d=value.toDouble(double(min)-1);
    require(std::isfinite(d) && std::floor(d)==d && d>=min && d<=max, label);
    return int(d);
}

std::array<float,9> eulerXyz(float3 r) {   // R = Rz * Ry * Rx, the convention of the transform modifier
    const float cx=std::cos(r.x),sx=std::sin(r.x),cy=std::cos(r.y),sy=std::sin(r.y),cz=std::cos(r.z),sz=std::sin(r.z);
    return {cz*cy, cz*sy*sx-sz*cx, cz*sy*cx+sz*sx,
            sz*cy, sz*sy*sx+cz*cx, sz*sy*cx-cz*sx,
            -sy,   cy*sx,          cy*cx};
}

// Mesh distance field of a closed mesh (SdfKind::MeshDistance), baked with the engine mesh distance baker.
void bakeMeshField(const Mesh& source,uint32_t dimension,const std::string& id,SdfOp& f) {
    std::vector<float3> positions;positions.reserve(source.vertices.size());
    // Snap to 10 micrometres: faces generated separately can differ by an ulp at shared corners,
    // and the baker welds exact positions only.
    auto snap=[](float c){return float(std::round(double(c)*1e5)/1e5);};
    for (const auto& v:source.vertices) positions.push_back({snap(v.pos.x),snap(v.pos.y),snap(v.pos.z)});
    bake::MeshDistanceGrid grid;std::string error;
    const bool baked=bake::bakeMeshDistanceGrid(positions,source.indices,dimension,render::mat4{},grid,error);
    require(baked,id+": "+error);
    f.dimension=int(grid.dimension);f.gridOrigin=grid.origin;f.gridSpacing=grid.spacing;f.grid=std::move(grid.samples);
}
SdfProgram compileFields(const Json& source,const std::atomic<bool>* cancel) {
    const auto& nodes=source["fields"];
    require(nodes.isArray() && nodes.size()>0 && nodes.size()<=kSdfMaxFields,"volume needs 1..48 fields");
    std::map<std::string,int> ids;
    SdfProgram program;
    auto& fields=program.ops;
    const std::map<std::string,SdfKind> kinds={{"sphere",SdfKind::Sphere},{"box",SdfKind::Box},
        {"cylinder",SdfKind::Cylinder},{"densityTexture",SdfKind::Density},{"noise",SdfKind::Noise},
        {"union",SdfKind::Union},{"subtract",SdfKind::Subtract},{"intersect",SdfKind::Intersect},
        {"roundedBox",SdfKind::RoundedBox},{"capsule",SdfKind::Capsule},{"torus",SdfKind::Torus},{"cone",SdfKind::Cone},
        {"ellipsoid",SdfKind::Ellipsoid},{"plane",SdfKind::Plane},{"mesh",SdfKind::MeshDistance},
        {"smoothUnion",SdfKind::SmoothUnion},{"smoothSubtract",SdfKind::SmoothSubtract},
        {"smoothIntersect",SdfKind::SmoothIntersect},{"shell",SdfKind::Shell},{"offset",SdfKind::Offset}};
    size_t texelCount=0,gridCount=0;
    for (const auto& row : nodes.items()) {
        const std::string id=row.getStr("id");
        require(!id.empty() && id.size()<=96 && !ids.count(id),"duplicate or empty volume field id");
        const auto kind=kinds.find(row.getStr("op"));
        require(kind!=kinds.end(),"unknown volume field operation");
        SdfOp f; f.kind=kind->second;
        auto operand=[&](const char* name) {
            const auto it=ids.find(row.getStr(name));
            require(it!=ids.end(),id+": "+name+" must reference an earlier field");
            return it->second;
        };
        auto positive=[&](const char* name,float fallback) {
            const float v=number(row[name],fallback,id);
            require(v>0,id+": "+name+" must be positive");
            return v;
        };
        switch (f.kind) {
        case SdfKind::Union: case SdfKind::Subtract: case SdfKind::Intersect:
            f.left=operand("a"); f.right=operand("b"); break;
        case SdfKind::SmoothUnion: case SdfKind::SmoothSubtract: case SdfKind::SmoothIntersect:
            f.left=operand("a"); f.right=operand("b"); f.k=positive("k",.1f);
            require(f.k<=100,id+": k must be at most 100"); break;
        case SdfKind::Shell:
            f.left=operand("input"); f.radius2=positive("thickness",.05f); break;
        case SdfKind::Offset:
            f.left=operand("input"); f.radius=number(row["amount"],0,id); break;
        default: {
            f.center=vector3(row["center"],{},id);
            f.size=vector3(row["size"],{1,1,1},id);
            require(std::min({f.size.x,f.size.y,f.size.z})>0,id+": size must be positive");
            if (f.kind==SdfKind::Sphere || f.kind==SdfKind::Cylinder || f.kind==SdfKind::Capsule ||
                f.kind==SdfKind::Torus || f.kind==SdfKind::Cone) {
                f.radius=number(row["radius"],.5f,id);
                require(f.radius>0,id+": radius must be positive");
            }
            if (f.kind==SdfKind::RoundedBox) {
                f.radius=number(row["radius"],.05f,id);
                require(f.radius>=0 && 2*f.radius<=std::min({f.size.x,f.size.y,f.size.z}),id+": radius outside [0, half the smallest size]");
            }
            if (f.kind==SdfKind::Torus) f.radius2=positive("tube",.1f);
            if (f.kind==SdfKind::Cone) {
                f.radius2=number(row["topRadius"],0,id);
                require(f.radius2>=0,id+": topRadius must not be negative");
            }
            if (f.kind==SdfKind::Noise) {
                if (row.has("input")) f.left=operand("input");
                f.frequency=number(row["frequency"],1,id);
                f.amplitude=number(row["amplitude"],.15f,id);
                f.seed=integer(row["seed"],0,0,1000000,"invalid volume noise seed");
                require(f.frequency>0 && f.frequency<=128,id+": frequency outside (0,128]");
            }
            if (f.kind==SdfKind::Density) {
                f.dimension=integer(row["dimension"],0,2,64,"invalid density texture dimension");
                const auto& data=row["texels"];
                const size_t total=size_t(f.dimension)*f.dimension*f.dimension;
                texelCount+=total;
                require(f.dimension>=2 && data.isArray() && data.size()==total && texelCount<=262144,
                        id+": density texture size or budget mismatch");
                f.threshold=number(row["threshold"],.5f,id);
                require(f.threshold>=0 && f.threshold<=1,id+": threshold outside [0,1]");
                f.texels.reserve(total);
                for (const auto& v:data.items()) {
                    require(v.isNumber(),"density texel must be an integer byte");
                    f.texels.push_back(uint8_t(integer(v,0,0,255,"invalid density texel")));
                }
            }
            if (f.kind==SdfKind::MeshDistance) {
                require(row["geometry"].isObject() && row["geometry"].getStr("kind")!="volumeCsg",
                        id+": mesh needs a non-volume geometry object");
                const Mesh source=modeling::geometry(row["geometry"],cancel);
                const uint32_t dimension=uint32_t(integer(row["dimension"],48,4,int(bake::kMeshDistanceMaxDimension),
                    "mesh field dimension must be an integer in [4,128]"));
                gridCount+=size_t(dimension)*dimension*dimension;
                require(gridCount<=4u*1024u*1024u,id+": mesh field lattice budget exceeded");
                bakeMeshField(source,dimension,id,f);
            }
            // Local frame (legacy noise and density textures stay axis aligned).
            if (f.kind!=SdfKind::Noise && f.kind!=SdfKind::Density) {
                if (row.has("rotation")) {
                    f.rotation=eulerXyz(vector3(row["rotation"],{},id+" rotation"));f.rotated=true;
                }
                const std::string mirror=row.getStr("mirror");
                for (char c:mirror) {
                    require(c=='x'||c=='y'||c=='z',id+": mirror lists axes x, y, z");
                    f.mirror|=uint8_t(1u<<(c-'x'));
                }
                if (row.has("repeat")) {
                    const auto& r=row["repeat"];
                    f.repeatSpacing=vector3(r["spacing"],{},id+" repeat spacing");
                    const float3 count=vector3(r["count"],{1,1,1},id+" repeat count");
                    const float c[3]={count.x,count.y,count.z},sp[3]={f.repeatSpacing.x,f.repeatSpacing.y,f.repeatSpacing.z};
                    int total=1;
                    for (int a=0;a<3;++a) {
                        require(c[a]>=1 && c[a]<=64 && std::floor(c[a])==c[a] && sp[a]>=0,id+": repeat count 1..64, spacing >= 0");
                        f.repeatCount[a]=int(c[a]);total*=f.repeatCount[a];
                    }
                    require(total<=4096,id+": repeat count product above 4096");
                }
                f.twist=number(row["twist"],0,id+" twist");
                f.bend=number(row["bend"],0,id+" bend");
                require(std::abs(f.twist)<=100 && std::abs(f.bend)<=100,id+": twist/bend outside +/-100 rad/m");
            }
        }
        }
        // Skipping empty bricks needs a 1-Lipschitz field; noise adds at most |amplitude|.
        switch (f.kind) {
        case SdfKind::Density: case SdfKind::Ellipsoid: case SdfKind::MeshDistance: program.lipschitz=false; break;
        case SdfKind::Noise: program.noiseMargin+=std::abs(f.amplitude); break;
        default: break;
        }
        if (f.twist!=0 || f.bend!=0 || f.repeatCount[0]*f.repeatCount[1]*f.repeatCount[2]>1) program.lipschitz=false;
        ids.emplace(id,int(fields.size()));
        fields.push_back(std::move(f));
    }
    require(nodes[nodes.size()-1].getStr("id")==source.getStr("root"),"volume root must be the final field");
    return program;
}

void fromCave(const terraweave::caverns::CaveMesh& surface,float3 lo,float3 step,int n,float3 cellOffset,Mesh& mesh) {
    const uint32_t base=uint32_t(mesh.vertices.size());
    for (uint32_t i:surface.indices) mesh.indices.push_back(base+i);
    for(const auto& v:surface.vertices) {
        auto& out=mesh.vertices.emplace_back();
        const float cx=cellOffset.x+v.x,cy=cellOffset.y+v.y,cz=cellOffset.z+v.z;
        out.pos={lo.x+cx*step.x,lo.y+cy*step.y,lo.z+cz*step.z};
        out.nrm=normalize({v.nx/step.x,v.ny/step.y,v.nz/step.z});
        out.uv={cx/n,cz/n};
    }
}
}

// GPU twins (Tolerance): field evaluation GpuSdfField.h (catalog modeling.sdf_field) and surface extraction
// GpuVolumeMesh.h (modeling.volume_mesh: the Caverns GPU mesh kernels with this function's lattice sampler).
// Surface of a compiled field program on an n^3 lattice over [lo, hi] (dense up to 64 cells, bricks above).
static Mesh meshFieldProgram(const SdfProgram& program,int n,float3 lo,float3 hi,bool skipBricks,const std::atomic<bool>* cancel) {
    const float3 step=(hi-lo)*(1.f/n);
    require(std::min({step.x,step.y,step.z})>1e-5f,"volume extent is empty or too small");
    auto checkCancel=[&] {if(cancel && cancel->load())throw std::runtime_error("build cancelled");};
    // Lattice node value; the extraction domain is closed when the authored field extends beyond it.
    auto node=[&](int x,int y,int z) {
        const float v=evaluateSdf(program,{lo.x+x*step.x,lo.y+y*step.y,lo.z+z*step.z});
        const bool boundary=!x||!y||!z||x==n||y==n||z==n;
        return boundary?std::min(0.f,v):v;
    };
    namespace caverns=terraweave::caverns;
    Mesh mesh;
    if (n<=64) {   // one chunk: the original dense path
        const int side=n+1;
        std::vector<float> grid(size_t(side)*side*side);
        for(int z=0;z<=n;++z) {
            checkCancel();
            for(int y=0;y<=n;++y)for(int x=0;x<=n;++x) grid[(size_t(z)*side+y)*side+x]=node(x,y,z);
        }
        const auto surface=caverns::generateCaveMeshSampled({}, {},uint32_t(n),100,[&](caverns::PointCm q) {
            checkCancel();
            return int64_t(std::llround(double(sdf_detail::trilinear(grid,side,float(q.x)*.01f,float(q.y)*.01f,float(q.z)*.01f))*1000000.));
        });
        fromCave(surface,lo,step,n,{0,0,0},mesh);
        return mesh;
    }
    // Sparse bricks of 16 cells. A brick is meshed when its field may cross zero: always for fields that are
    // not 1-Lipschitz (dense), otherwise when |value at its centre| <= half diagonal + noise margin.
    constexpr int B=16;
    const bool skipEmpty=program.lipschitz && skipBricks;
    const int bricks=(n+B-1)/B;
    const float diag=.5f*std::sqrt(float(B*B)*(step.x*step.x+step.y*step.y+step.z*step.z));
    struct Brick { std::vector<float> values; };
    std::unordered_map<uint32_t,Brick> active;
    const auto keyOf=[&](int bx,int by,int bz){return uint32_t((bz*bricks+by)*bricks+bx);};
    size_t samples=0;
    for (int bz=0;bz<bricks;++bz) for (int by=0;by<bricks;++by) {
        checkCancel();
        for (int bx=0;bx<bricks;++bx) {
            if (skipEmpty) {
                const float cx=std::min(float(bx*B)+.5f*B,float(n)),cy=std::min(float(by*B)+.5f*B,float(n)),cz=std::min(float(bz*B)+.5f*B,float(n));
                const float v=evaluateSdf(program,{lo.x+cx*step.x,lo.y+cy*step.y,lo.z+cz*step.z});
                const bool touchesBoundary=!bx||!by||!bz||(bx+1)*B>=n||(by+1)*B>=n||(bz+1)*B>=n;
                if (std::abs(v)>diag+program.noiseMargin && !(touchesBoundary && v>0)) continue;
            }
            samples+=size_t(B+1)*(B+1)*(B+1);
            require(samples<=size_t(48)*1024*1024,"volume needs too many samples; lower the resolution or simplify the field");
            Brick b;b.values.resize(size_t(B+1)*(B+1)*(B+1));
            for (int z=0;z<=B;++z) for (int y=0;y<=B;++y) for (int x=0;x<=B;++x) {
                const int gx=std::min(bx*B+x,n),gy=std::min(by*B+y,n),gz=std::min(bz*B+z,n);
                b.values[(size_t(z)*(B+1)+y)*(B+1)+x]=node(gx,gy,gz);
            }
            active.emplace(keyOf(bx,by,bz),std::move(b));
        }
    }
    // Lattice value anywhere: from an active brick, otherwise evaluated directly (same value as a dense grid).
    auto lattice=[&](int x,int y,int z) {
        x=std::clamp(x,0,n);y=std::clamp(y,0,n);z=std::clamp(z,0,n);
        const int bx=std::min(x/B,bricks-1),by=std::min(y/B,bricks-1),bz=std::min(z/B,bricks-1);
        const auto it=active.find(keyOf(bx,by,bz));
        if (it==active.end()) return node(x,y,z);
        return it->second.values[(size_t(z-bz*B)*(B+1)+(y-by*B))*(B+1)+(x-bx*B)];
    };
    auto interpolate=[&](float x,float y,float z) {   // the dense path's trilinear over the whole lattice
        x=std::clamp(x,0.f,float(n));y=std::clamp(y,0.f,float(n));z=std::clamp(z,0.f,float(n));
        const int i=std::min(int(x),n-1),j=std::min(int(y),n-1),k=std::min(int(z),n-1);
        auto row=[&](int yy,int zz){return std::lerp(lattice(i,yy,zz),lattice(i+1,yy,zz),x-i);};
        return std::lerp(std::lerp(row(j,k),row(j+1,k),y-j),std::lerp(row(j,k+1),row(j+1,k+1),y-j),z-k);
    };
    struct KeyHash { size_t operator()(const std::array<uint32_t,6>& k) const {
        uint64_t h=1469598103934665603ull;for (uint32_t v:k) h=(h^v)*1099511628211ull;return size_t(h);} };
    std::unordered_map<std::array<uint32_t,6>,uint32_t,KeyHash> welded;
    for (int bz=0;bz<bricks;++bz) for (int by=0;by<bricks;++by) for (int bx=0;bx<bricks;++bx) {
        if (!active.count(keyOf(bx,by,bz))) continue;
        checkCancel();
        // Cells past n in an edge brick have clamped, closed (<= 0) corners and emit nothing.
        const auto surface=caverns::generateCaveMeshSampled({}, {bx,by,bz},uint32_t(B),100,[&](caverns::PointCm q) {
            return int64_t(std::llround(double(interpolate(float(q.x)*.01f,float(q.y)*.01f,float(q.z)*.01f))*1000000.));
        });
        // Weld identical corners (the mesher emits three vertices per triangle) so large volumes stay in budget.
        Mesh part;fromCave(surface,lo,step,n,{float(bx*B),float(by*B),float(bz*B)},part);
        for (uint32_t i:part.indices) {
            const auto& v=part.vertices[i];
            std::array<uint32_t,6> key;
            std::memcpy(key.data(),&v.pos,12);std::memcpy(key.data()+3,&v.nrm,12);
            auto [it,added]=welded.try_emplace(key,uint32_t(mesh.vertices.size()));
            if (added) mesh.vertices.push_back(v);
            mesh.indices.push_back(it->second);
        }
        require(mesh.vertices.size()<=500000 && mesh.indices.size()<=1500000,
                "volume surface exceeds the geometry budget (500000 vertices); lower the resolution");
    }
    return mesh;
}

Mesh volumeCsgGeometry(const Json& source,const std::atomic<bool>* cancel) {
    const auto program=compileFields(source,cancel);
    const int n=integer(source["resolution"],16,4,512,"volume resolution must be an integer in [4,512]");
    const float3 lo=vector3(source["min"],{-1,-1,-1},"volume min");
    const float3 hi=vector3(source["max"],{1,1,1},"volume max");
    return meshFieldProgram(program,n,lo,hi,source.getBool("skipEmpty",true),cancel);   // skipEmpty false: mesh every brick (checks)
}

// Voxel remesh: the closed input becomes a mesh distance field and is re-extracted as an even triangle surface over
// its bounds plus a two-cell margin.
Mesh remeshVolume(const Mesh& source,int resolution,int dimension,const std::atomic<bool>* cancel) {
    require(resolution>=8 && resolution<=256,"remesh resolution must be an integer in [8,256]");
    require(dimension>=4 && dimension<=int(bake::kMeshDistanceMaxDimension),"remesh dimension must be an integer in [4,128]");
    require(!source.indices.empty(),"remesh needs a closed mesh");
    float3 lo=source.vertices[0].pos,hi=lo;
    for (const auto& v:source.vertices) {
        lo={std::min(lo.x,v.pos.x),std::min(lo.y,v.pos.y),std::min(lo.z,v.pos.z)};
        hi={std::max(hi.x,v.pos.x),std::max(hi.y,v.pos.y),std::max(hi.z,v.pos.z)};
    }
    const float extent=std::max({hi.x-lo.x,hi.y-lo.y,hi.z-lo.z,1e-3f});
    const float margin=2.f*extent/float(resolution);
    const float3 centre=(lo+hi)*.5f;
    const float half=.5f*extent+margin;
    SdfProgram program;
    SdfOp f;f.kind=SdfKind::MeshDistance;
    bakeMeshField(source,uint32_t(dimension),"remesh",f);
    program.ops.push_back(std::move(f));
    program.lipschitz=false;
    return meshFieldProgram(program,resolution,centre-float3{half,half,half},centre+float3{half,half,half},false,cancel);
}
} // namespace aiverse::modeling
