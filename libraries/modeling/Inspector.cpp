#include <aiverselib/modeling/Inspector.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <queue>
#include <set>

namespace aiverse::modeling {
namespace {
using V = float3;
using Key = std::array<long long, 3>;
using Line = std::array<V, 2>;
using Polygon = std::vector<V>;

Json scalar(double x) {
    require(std::isfinite(x), "invalid inspection result");
    return Json::number(x, 9);
}
Json point(V p) {
    auto a = Json::array();
    for (float x : {p.x,p.y,p.z}) a.push(scalar(x));
    return a;
}
V readPoint(const Json& a) {
    require(a.size()==3, "expected three coordinates");
    return vector3(a, {}, "inspection point");
}
void append(Json& a, V p) {
    for (float x : {p.x,p.y,p.z}) a.push(scalar(x));
}

struct Surface {
    std::vector<V> soup, vertices;
    std::vector<int> ids;
    std::vector<std::vector<int>> graph;
    V lo{}, hi{};
    bool closed = false;

    Json measure() {
        require(!soup.empty() && soup.size()%3==0, "invalid triangle mesh");
        lo=hi=soup.front();
        for (V p:soup) {
            lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
            hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
        }
        // Weld duplicated UV seams and pole vertices in model-relative coordinates.
        const double step=std::max(1e-12, double(length(hi-lo))*1e-6);
        std::map<Key,int> weld;
        for (V p:soup) {
            V q=p-lo;
            Key k{std::llround(q.x/step),std::llround(q.y/step),std::llround(q.z/step)};
            auto [it, fresh]=weld.emplace(k,int(vertices.size()));
            if (fresh) vertices.push_back(p);
            ids.push_back(it->second);
        }
        graph.resize(vertices.size());
        std::map<std::pair<int,int>,std::pair<int,int>> edges;
        double area=0, volume=0;
        for (size_t i=0;i<soup.size();i+=3) {
            int a=ids[i], b=ids[i+1], c=ids[i+2];
            if (a==b || b==c || a==c) continue;
            V n=cross(soup[i+1]-soup[i],soup[i+2]-soup[i]);
            area+=length(n)*.5;
            volume+=dot(soup[i]-lo,n)/6.;
            for (int j=0;j<3;++j) {
                int u=ids[i+j], v=ids[i+(j+1)%3];
                auto& e=edges[std::minmax(u,v)];
                ++e.first;
                e.second+=u<v?1:-1;
                graph[u].push_back(v);
                graph[v].push_back(u);
            }
        }
        closed=area>0 && std::all_of(edges.begin(),edges.end(),[](auto& e){
            return e.second.first==2 && e.second.second==0;
        });
        auto r=Json::object();
        r.set("min",point(lo)); r.set("max",point(hi)); r.set("size",point(hi-lo));
        r.set("area",scalar(area)); r.set("closed",Json::fromBool(closed));
        r.set("volume",closed?scalar(std::abs(volume)):Json{});
        return r;
    }

    // Shortest edge path with the two picked points inserted into their faces.
    Polygon route(int from, V a, int to, V b) const {
        if (from==to) return {a,b};
        using Item=std::pair<double,int>;
        std::priority_queue<Item,std::vector<Item>,std::greater<Item>> queue;
        std::vector<double> dist(vertices.size(),INFINITY);
        std::vector<int> prev(vertices.size(),-1);
        for (int j=0;j<3;++j) {
            int id=ids[3*from+j];
            dist[id]=length(vertices[id]-a);
            queue.emplace(dist[id],id);
        }
        while (!queue.empty()) {
            auto [d,u]=queue.top(); queue.pop();
            if (d!=dist[u]) continue;
            for (int v:graph[u]) {
                double next=d+length(vertices[u]-vertices[v]);
                if (next<dist[v]) {
                    dist[v]=next; prev[v]=u; queue.emplace(next,v);
                }
            }
        }
        int end=-1;
        double best=INFINITY;
        for (int j=0;j<3;++j) {
            int id=ids[3*to+j];
            double d=dist[id]+length(vertices[id]-b);
            if (d<best) { best=d; end=id; }
        }
        require(end>=0,"disconnected surface anchors");
        Polygon path{b};
        for (;end>=0;end=prev[end]) path.push_back(vertices[end]);
        path.push_back(a);
        std::reverse(path.begin(),path.end());
        return path;
    }
};

struct Plane {
    V n;
    float d;
    float side(V p) const { return dot(n,p)-d; }
};
std::vector<Plane> planes(const Json& s,float t) {
    std::vector<Plane> out;
    require(s["planes"].size()<=6,"at most six section planes");
    for (auto& p:s["planes"].items()) {
        V n=readPoint(p["normal"]);
        require(length(n)>1e-7f,"zero plane normal");
        out.push_back({normalize(n),number(p["offset"],0,"offset")+t*number(p["speed"],0,"speed")});
    }
    if (s.has("box")) {
        auto a=readPoint(s["box"][0]), b=readPoint(s["box"][1]);
        require(a.x<b.x && a.y<b.y && a.z<b.z,"invalid section box");
        for (V n:{V{1,0,0},V{0,1,0},V{0,0,1}}) {
            out.push_back({n,dot(n,b)});
            out.push_back({n*-1,-dot(n,a)});
        }
    }
    return out;
}
Polygon clip(const Polygon& input,Plane plane) {
    Polygon out;
    if (input.empty()) return out;
    V a=input.back();
    for (V b:input) {
        float x=plane.side(a), y=plane.side(b);
        if ((x>0)!=(y>0)) out.push_back(a+(b-a)*(x/(x-y)));
        if (y<=0) out.push_back(b);
        a=b;
    }
    return out;
}

// Slice each plane independently, then trim its contour and filled strips by all other planes.
// Even/odd spans preserve holes and multiple disconnected contours.
void section(const Surface& mesh,const std::vector<Plane>& cuts,Json& result,size_t& budget) {
    auto lines=Json::array(), caps=Json::array();
    for (auto& plane:cuts) {
        std::vector<Line> segments;
        auto axis=normalize(cross(plane.n,std::abs(plane.n.x)<.8f?V{1,0,0}:V{0,1,0}));
        auto across=cross(plane.n,axis);
        std::set<float> levels;
        for (size_t i=0;i<mesh.soup.size();i+=3) {
            Line edge{};
            int count=0;
            for (int j=0;j<3;++j) {
                V a=mesh.soup[i+j],b=mesh.soup[i+(j+1)%3];
                float x=plane.side(a),y=plane.side(b);
                if ((x>0)!=(y>0)) edge[count++]=a+(b-a)*(x/(x-y));
            }
            if (count!=2 || length(edge[1]-edge[0])<1e-9f) continue;
            V a=edge[0], b=edge[1];
            bool visible=true;
            for (auto& other:cuts) if (&other!=&plane) {
                float x=other.side(a),y=other.side(b);
                if (x>0 && y>0) {visible=false;break;}
                if ((x>0)!=(y>0)) (x>0?a:b)=a+(b-a)*(x/(x-y));
            }
            if (visible) {append(lines,a);append(lines,b);}
            if (dot(axis,edge[0])>dot(axis,edge[1])) std::swap(edge[0],edge[1]);
            if (dot(axis,edge[0])==dot(axis,edge[1])) continue;
            segments.push_back(edge);
            for (auto p:edge) levels.insert(dot(axis,p));
        }
        if (!mesh.closed || levels.empty()) continue;
        require(levels.size()*segments.size()<=8000000,"section complexity limit");
        auto at=[&](const Line& e,float h) {
            float l=dot(axis,e[0]),r=dot(axis,e[1]);
            return e[0]+(e[1]-e[0])*((h-l)/(r-l));
        };
        float low=*levels.begin();
        for (float high:levels) {
            if (high==low) continue;
            std::vector<Line> spans;
            for (auto& e:segments) if (dot(axis,e[0])<=low && dot(axis,e[1])>=high)
                spans.push_back({at(e,low),at(e,high)});
            std::sort(spans.begin(),spans.end(),[&](const Line& a,const Line& b){
                return dot(across,a[0]+a[1])<dot(across,b[0]+b[1]);
            });
            for (size_t j=1;j<spans.size();j+=2) {
                auto a=spans[j-1],b=spans[j];
                Polygon poly{a[0],a[1],b[1],b[0]};
                for (auto& other:cuts) if (&other!=&plane) poly=clip(poly,other);
                for (size_t k=2;k<poly.size();++k) {
                    require(++budget<=65000,"section output too large");
                    for (V p:{poly[0],poly[k-1],poly[k]}) append(caps,p);
                }
            }
            low=high;
        }
    }
    result.set("contour",std::move(lines)); result.set("caps",std::move(caps));
}

Json resolve(const Json& mark,const std::map<std::string,Surface>& surfaces,
             const std::map<std::string,mat4>& transforms) {
    auto kind=mark.getStr("kind");
    auto& anchors=mark["anchors"];
    require(anchors.size()>=1 && anchors.size()<=64 && mark.getStr("text").size()<=1024,"invalid annotation");
    Polygon path;
    std::vector<int> faces;
    for (auto& a:anchors.items()) {
        auto node=a.getStr("node");
        require(transforms.count(node),"missing anchor node "+node);
        if (a.has("local")) {
            path.push_back(transforms.at(node).transformPoint(readPoint(a["local"])));
            faces.push_back(-1);
        } else {
            require(surfaces.count(node),"anchor has no surface");
            auto& v=surfaces.at(node).soup;
            auto f=a.getInt("face",-1);
            require(f>=0 && size_t(f)<v.size()/3 && a["face"].toDouble()==double(f),"invalid anchor face");
            V w=readPoint(a["weights"]);
            require(w.x>=0 && w.y>=0 && w.z>=0 && std::abs(w.x+w.y+w.z-1)<1e-5f,"invalid barycentric weights");
            path.push_back(v[3*f]*w.x+v[3*f+1]*w.y+v[3*f+2]*w.z);
            faces.push_back(int(f));
        }
    }
    auto r=mark;
    if (kind=="surface") {
        auto node=anchors[0].getStr("node");
        require(path.size()==2 && node==anchors[1].getStr("node") && faces[0]>=0 && faces[1]>=0,
                "pick two surface points on one mesh");
        path=surfaces.at(node).route(faces[0],path[0],faces[1],path[1]);
    }
    if (kind=="surface" || kind=="line" || kind=="radius" || kind=="diameter") {
        require(path.size()>=2 && (kind=="surface" || kind=="line" || path.size()==2),"expected two points");
        double d=0;
        for (size_t i=1;i<path.size();++i) d+=length(path[i]-path[i-1]);
        r.set("value",scalar(kind=="diameter"?2*d:d));
    } else if (kind=="angle") {
        require(path.size()==3,"pick start, vertex and end");
        auto a=path[0]-path[1], b=path[2]-path[1];
        require(length(a)>1e-8 && length(b)>1e-8,"coincident angle points");
        r.set("value",scalar(std::atan2(length(cross(a,b)),dot(a,b))*180./3.141592653589793));
    } else if (kind=="region") {
        require(path.size()>=3,"region needs three points");
        V n{};
        for (size_t i=2;i<path.size();++i) n=n+cross(path[i-1]-path[0],path[i]-path[0]);
        r.set("value",scalar(length(n)*.5));
    } else if (kind=="arrow") require(path.size()==2,"arrow needs two points");
    else require((kind=="point" || kind=="label" || kind=="comment") && path.size()==1,"invalid annotation kind or count");
    auto points=Json::array();
    for (auto p:path) points.push(point(p));
    r.set("points",std::move(points));
    return r;
}
} // namespace

Json inspectModel(const Model& m,const Json& s,const Json& request) {
    return inspectPose(m,s,samplePose(m,request),number(request["time"],0,"time"));
}

Json inspectPose(const Model& m,const Json& s,const Pose& pose,float t) {
    require(pose.size()==m.nodes.size() && std::isfinite(t),"invalid inspection pose");
    require(s.isNull() || s.isObject(),"inspector must be an object");
    for (auto key:{"marks","planes","hidden"}) require(!s.has(key)||s[key].isArray(),"expected inspector array");
    require(s["marks"].size()<=128 && s["hidden"].size()<=512,"inspection limit");
    auto cuts=planes(s,t);
    auto result=Json::object(), parts=Json::array(), marks=Json::array(), equations=Json::array();
    for (auto p:cuts) {append(equations,p.n); equations.push(scalar(p.d));}
    result.set("planes",std::move(equations));
    std::vector<mat4> world,palette;
    worldMatrices(m,pose,world);
    std::map<std::string,mat4> transforms;
    std::map<std::string,Surface> surfaces;
    size_t budget=0;
    std::set<std::string> hidden;
    for (auto& id:s["hidden"].items()) hidden.insert(id.str());
    auto solo=s.getStr("isolate");
    for (size_t i=0;i<m.nodes.size();++i) {
        auto& n=m.nodes[i];
        transforms.emplace(n.name,world[i]);
        if (n.mesh<0) continue;
        auto& mesh=surfaces[n.name];
        auto xyz=Json::array();
        auto& primitives=m.meshes.at(n.mesh).primitives;
        for (auto& prim:primitives) {
            budget+=prim.indexCount/3;
            require(budget<=65000,"reduce inspector mesh to 65000 triangles including caps");
            palette.clear();
            if (n.skin>=0) paletteMatrices(m,m.skins.at(n.skin),prim,world,palette);
            for (uint32_t k=0;k<prim.indexCount;++k) {
                auto& v=m.vertices.at(m.indices.at(prim.firstIndex+k));
                V p{};
                if (palette.empty()) p=world[i].transformPoint(v.pos);
                else for (int j=0;j<4;++j) if (v.weights[j])
                    p=p+palette.at(v.joints[j]).transformPoint(v.pos)*(float(v.weights[j])/255.f);
                append(xyz,p);
                mesh.soup.push_back(p);
            }
        }
        auto part=mesh.measure();
        part.set("node",Json::string(n.name));
        part.set("triangles",std::move(xyz));
        section(mesh,cuts,part,budget);
        auto color=m.materials.at(primitives.front().material).baseColor;
        part.set("color",point({color.x,color.y,color.z}));
        float alpha=number(s["opacity"][n.name],color.w,"opacity");
        require(alpha>=0 && alpha<=1,"opacity outside 0..1");
        part.set("alpha",scalar(hidden.count(n.name)||(!solo.empty() && n.name!=solo)?0:alpha));
        parts.push(std::move(part));
    }
    require(solo.empty() || surfaces.count(solo),"unknown isolated mesh");
    size_t routes=0;
    for (auto& a:s["marks"].items()) {
        if (a.getStr("kind")=="surface") require(++routes<=16,"surface route limit");
        marks.push(resolve(a,surfaces,transforms));
    }
    result.set("parts",std::move(parts));
    result.set("marks",std::move(marks));
    return result;
}
} // namespace aiverse::modeling
