#include "StudioPlugin.h"
#include "engine/core/ApiVersion.h"
#include "Workspace.h"
#include "PackageTool.h"
#include "engine/platform/EngineDir.h"
#include "engine/pack/Sha256.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <array>
#include <charconv>
#include <algorithm>
#include <cctype>
#include <vector>
#include <chrono>
#include <map>
#include <mutex>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace aiverse::editor {
namespace {
namespace fs = std::filesystem;
fs::path pluginRoot() {
    // Never resolve a native module relative to the project or current directory.
#ifdef _WIN32
    if (auto path=_wgetenv(L"AIVERSE_STUDIO_PLUGIN_HOME")) return fs::path(path);
    if (auto path=_wgetenv(L"LOCALAPPDATA")) return fs::path(path)/"AIVERSE"/"StudioPlugins";
#else
    if (auto path=std::getenv("AIVERSE_STUDIO_PLUGIN_HOME")) return fs::path(path);
    if (auto path=std::getenv("HOME")) return fs::path(path)/".aiverse"/"StudioPlugins";
#endif
    return {};
}
std::string read(const fs::path& file, size_t limit) {
    if (fs::is_symlink(file)||!fs::is_regular_file(file)) throw std::runtime_error("Missing package file");
    auto size=fs::file_size(file);
    if (!size||size>limit) throw std::runtime_error("Invalid package size");
    std::string data(size,'\0');
    if (!std::ifstream(file,std::ios::binary).read(data.data(),size)) throw std::runtime_error("Package read failed");
    return data;
}
// A file a package manifest lists in "files", checked against its SHA-256.
std::string verifiedFile(const fs::path& dir, const Json& info, const std::string& name, size_t limit) {
    auto bytes=read(dir/name,limit);
    auto digest=pack::sha256(bytes.data(),bytes.size());
    if (info["files"].getStr(name)!=pack::toHex(digest.data(),digest.size()))
        throw std::runtime_error("Damaged package file: "+name+". Reinstall it in Plugin Manager.");
    return bytes;
}
// AIVERSE_STUDIO_SAFE_MODE=1: no plugin code runs this session (native modules and trusted UI modules).
bool safeMode() {
    const char* v=std::getenv("AIVERSE_STUDIO_SAFE_MODE");
    return v && std::string(v)=="1";
}
Json call(PluginRequest invoke, const std::string& op, const std::string& project, const std::string& params) {
    struct Response { bool error=true; std::string value; } result;
    invoke(op.c_str(),project.c_str(),params.c_str(),&result,[](void* ctx,int error,const char* text){
        auto& r=*static_cast<Response*>(ctx);
        r.value=text;
        r.error=error!=0;
    });
    if (result.error) throw std::runtime_error(result.value);
    return Json::parse(result.value);
}
// ------------------------------------------------------------------ native packages
// Every installed package with plugin.json loads at start through one generic loader. The ABI, not the plugin id,
// selects the entry points: aiverse-studio-plugin-1 (current) and the legacy aiverse-medical-1 / aiverse-studio-1
// layouts kept for one release. No plugin id is known to the engine.
bool pluginId(const std::string& id);
const char* hostTarget() {
#if defined(__APPLE__)
    const char* os="darwin";
#elif defined(_WIN32)
    const char* os="windows";
#else
    const char* os="linux";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    static const std::string target=std::string(os)+"-"+(std::string(os)=="linux" ? "aarch64" : "arm64");
#elif defined(_WIN32)
    static const std::string target=std::string(os)+"-amd64";
#else
    static const std::string target=std::string(os)+"-x86_64";
#endif
    return target.c_str();
}
constexpr const char* kPluginAbi="aiverse-studio-plugin-1";
struct LegacyAbi { const char *abi, *module, *symbol; bool projectScoped, window; std::set<std::string> extends; };
const std::vector<LegacyAbi>& legacyAbis() {
    static const std::vector<LegacyAbi> list{
        // Extends the built-in Modeling and Simulation Profiler windows; its ops run through the Modeling tool group.
        {"aiverse-medical-1","medical.module","aiverseMedicalV1",false,false,{"modeling","simulation_profiler"}},
        // One window of its own; ops need the open project.
        {"aiverse-studio-1","plugin.module","aiverseStudioV1",true,true,{}},
    };
    return list;
}
struct Package {
    std::string id,abi,version,title,reason;
    bool loaded=false,projectScoped=true;
    PluginRequest invoke=nullptr;
    Json operations=Json::array(), windows=Json::array();
    std::string script,style;
    std::set<std::string> extends;
};
// This is the host API, independent of the package version and its dependencies.
void checkPluginApi(const Json& info) {
    if (!info.has("minApiVersion")) return; // legacy Studio contract
    const auto text=info.getStr("minApiVersion");
    const auto dot=text.find('.');
    const auto parse=[](std::string_view value) {
        if (value.empty() || value.size()>9 || value.front()<'0' || value.front()>'9' ||
            (value.size()>1 && value.front()=='0')) return -1;
        int n=0;
        const auto end=value.data()+value.size();
        const auto [next,ec]=std::from_chars(value.data(),end,n);
        return ec==std::errc{} && next==end ? n : -1;
    };
    const int major=dot==std::string::npos ? -1 : parse(std::string_view(text).substr(0,dot));
    const int minor=dot==std::string::npos ? -1 : parse(std::string_view(text).substr(dot+1));
    if (major<0 || minor<0) throw std::runtime_error("Invalid minApiVersion: expected major.minor");
    if (!apiCompatible(major,minor))
        throw std::runtime_error("Requires Studio API "+text+" (same major). Host API: "+kApiVersionString);
}

std::array<unsigned,3> semver(std::string_view v) {
    std::array<unsigned,3> parts{};
    for (int i=0;i<3;++i) {
        auto end=v.data()+v.size();
        auto [next,ec]=std::from_chars(v.data(),end,parts[i]);
        if(ec!=std::errc{} || (i==2 ? next!=end : next==end || *next!='.')) throw std::runtime_error("Invalid version");
        if(i<2) v.remove_prefix(next-v.data()+1);
    }
    return parts;
}
// ">=1.5.3", ">=1.0.0 <2.0.0", "1.5.3" (minimum) or empty (any).
bool inRange(const std::string& version, const std::string& range) {
    const auto have=semver(version);
    size_t at=0;
    while (at<range.size()) {
        while (at<range.size() && range[at]==' ') ++at;
        size_t next=range.find(' ',at);
        std::string part=range.substr(at,next==std::string::npos ? std::string::npos : next-at);
        at=next==std::string::npos ? range.size() : next;
        if (part.empty()) continue;
        std::string op=">=";
        for (const char* candidate:{">=","<=",">","<","="})
            if (part.rfind(candidate,0)==0) { op=candidate; part=part.substr(op.size()); break; }
        const auto want=semver(part);
        const bool ok=op==">=" ? have>=want : op==">" ? have>want : op=="<=" ? have<=want : op=="<" ? have<want : have==want;
        if (!ok) return false;
    }
    return true;
}
// {"id": "range"}, [{"id": ..., "version": "range"}], legacy [{"id": ..., "baseline": "1.5.3"}] or ["id"].
std::vector<std::pair<std::string,std::string>> requirements(const Json& info) {
    std::vector<std::pair<std::string,std::string>> out;
    const auto& raw=info["requires"];
    if (raw.isObject()) for (const auto& [id,range]:raw.members()) out.emplace_back(id,range.str());
    else for (const auto& r:raw.items()) {
        if (r.isString()) out.emplace_back(r.str(),"");
        else if (r.isObject()) out.emplace_back(r.getStr("id"),r.getStr("version",r.getStr("baseline")));
    }
    for (const auto& [id,range]:out) if (!pluginId(id)) throw std::runtime_error("Invalid plugin requirement");
    return out;
}
std::set<std::string> disabledPlugins(const fs::path& root) {
    std::set<std::string> out;
    try {
        const auto state=Json::parse(read(root/"state.json",256<<10));
        for (const auto& id:state["disabled"].items()) if (pluginId(id.str())) out.insert(id.str());
    } catch (const std::exception&) {}  // no or damaged state: everything installed is enabled
    return out;
}
void* openModule(const fs::path& path, const char* symbol, void** handleOut) {
    // Process lifetime. A running workspace retains function pointers until restart.
#ifdef _WIN32
    auto handle=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    *handleOut=handle;
    return handle ? reinterpret_cast<void*>(GetProcAddress(handle,symbol)) : nullptr;
#else
    auto handle=dlopen(path.c_str(),RTLD_NOW|RTLD_LOCAL);
    *handleOut=handle;
    return handle ? dlsym(handle,symbol) : nullptr;
#endif
}
void* moduleSymbol(void* handle, const char* symbol) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle),symbol));
#else
    return dlsym(handle,symbol);
#endif
}
// Title for a legacy package without one: "hospital-sdk" -> "Hospital SDK".
std::string titleFromId(const std::string& id) {
    std::string out;
    size_t at=0;
    while (at<=id.size()) {
        size_t next=id.find('-',at);
        std::string word=id.substr(at,next==std::string::npos ? std::string::npos : next-at);
        if (!word.empty()) {
            // Short words without vowels are abbreviations (sdk -> SDK); others are capitalized (kit -> Kit).
            if (word.size()<=3 && word.find_first_of("aeiouy")==std::string::npos)
                for (auto& c:word) c=char(std::toupper(static_cast<unsigned char>(c)));
            else word[0]=char(std::toupper(static_cast<unsigned char>(word[0])));
            out+=(out.empty() ? "" : " ")+word;
        }
        if (next==std::string::npos) break;
        at=next+1;
    }
    return out;
}
bool opName(const std::string& name) {
    if (name.empty() || name.size()>64) return false;
    for (char c:name) if (!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_')) return false;
    return true;
}
// Verifies and loads one package whose requirements are already loaded.
void loadPackage(Package& p, const fs::path& dir, const Json& info, const std::vector<Package>& ready) {
    auto verified=[&](const std::string& name,size_t limit){ return verifiedFile(dir,info,name,limit); };
    std::string module, symbol, ui, style;
    if (p.abi==kPluginAbi) {
        const auto& entry=info["entry"];
        ui=entry.getStr("ui");style=entry.getStr("style");
        module=entry["native"].getStr(hostTarget());
        if (entry["native"].isObject() && entry["native"].size() && module.empty())
            throw std::runtime_error("No native module for "+std::string(hostTarget()));
        if (!module.empty() && info.getStr("trust")!="trusted") throw std::runtime_error("A native module needs trust: trusted");
        symbol="aiverseStudioPluginV1";
        for (const auto& w:info["contributes"]["windows"].items()) p.windows.push(w);
    } else {
        const auto legacy=std::find_if(legacyAbis().begin(),legacyAbis().end(),[&](const LegacyAbi& a){return p.abi==a.abi;});
        module=legacy->module;symbol=legacy->symbol;ui="panel.js";style="panel.css";
        p.projectScoped=legacy->projectScoped;p.extends=legacy->extends;
        if (legacy->window) {
            auto w=Json::object();
            w.set("id",Json::string("main"));w.set("title",Json::string(p.title));
            p.windows.push(std::move(w));
        }
    }
    if (!ui.empty()) p.script=verified(ui,4<<20);
    if (!style.empty()) p.style=verified(style,1<<20);
    // A native dependency is bound once: the first required package that has a module.
    PluginRequest dependency=nullptr;
    for (const auto& [id,range]:requirements(info))
        for (const auto& r:ready) if (r.id==id && r.invoke && !dependency) dependency=r.invoke;
    if (!module.empty()) {
        verified(module,256<<20);
        void* handle=nullptr;
        p.invoke=reinterpret_cast<PluginRequest>(openModule(dir/module,symbol.c_str(),&handle));
        if (!p.invoke) throw std::runtime_error("Cannot load module for this platform");
        auto bind=reinterpret_cast<void(*)(PluginRequest)>(moduleSymbol(handle,"aiverseBindV1"));
        if (p.abi=="aiverse-studio-1" && !bind) throw std::runtime_error("Missing dependency entry point");
        if (p.abi=="aiverse-studio-1" && !dependency) throw std::runtime_error("Missing required native plugin");
        if (bind && dependency) bind(dependency);
        p.operations=call(p.invoke,"","","{}");
        std::string prefix=p.id;
        std::replace(prefix.begin(),prefix.end(),'-','_');
        std::set<std::string> seen;
        for (const auto& op:p.operations.items()) {
            const auto name=op.getStr("name");
            if (!opName(name) || !op["schema"].isObject() || !seen.insert(name).second ||
                (p.abi==kPluginAbi && name.rfind(prefix+"_",0)!=0))
                throw std::runtime_error("Invalid operation: "+name);
        }
    }
    p.loaded=true;
}
const std::vector<Package>& packages() {
    static const std::vector<Package> list=[]{
        std::vector<Package> out;
        auto root=pluginRoot();
        std::error_code ec;
        if (!root.is_absolute() || !fs::is_directory(root,ec)) return out;
        const auto disabled=disabledPlugins(root);
        std::vector<std::pair<Package,Json>> pending;
        std::vector<std::string> ids;
        for (const auto& entry:fs::directory_iterator(root,ec)) {
            const auto id=entry.path().filename().string();
            if (entry.is_directory() && !entry.is_symlink() && pluginId(id) && fs::is_regular_file(entry.path()/"plugin.json",ec))
                ids.push_back(id);
        }
        std::sort(ids.begin(),ids.end());
        for (const auto& id:ids) {
            Package p;p.id=id;p.title=titleFromId(id);
            Json info;
            try {
                info=Json::parse(read(root/id/"plugin.json",64<<10));
                p.abi=info.getStr("abi");p.version=info.getStr("version");
                if (!info.getStr("title").empty()) p.title=info.getStr("title");
                semver(p.version);
                checkPluginApi(info);
                const bool known=p.abi==kPluginAbi || std::any_of(legacyAbis().begin(),legacyAbis().end(),
                    [&](const LegacyAbi& a){return p.abi==a.abi;});
                if (info.getStr("id")!=id || !known) throw std::runtime_error("Incompatible package");
                if (disabled.count(id)) p.reason="Disabled in Plugin Manager.";
                else if (safeMode()) p.reason="Safe mode: plugins are off for this session.";
            } catch (const std::exception& e) { p.reason=e.what(); }
            pending.emplace_back(std::move(p),std::move(info));
        }
        // Load in dependency order; a package waits until every requirement is loaded and in range.
        for (bool progress=true;progress;) {
            progress=false;
            for (auto it=pending.begin();it!=pending.end();) {
                auto& [p,info]=*it;
                if (!p.reason.empty()) { out.push_back(std::move(p));it=pending.erase(it);progress=true;continue; }
                bool waiting=false;
                try {
                    for (const auto& [id,range]:requirements(info)) {
                        auto r=std::find_if(out.begin(),out.end(),[&](const Package& x){return x.id==id;});
                        if (r==out.end()) {
                            if (std::none_of(pending.begin(),pending.end(),[&](const auto& x){return x.first.id==id;}))
                                throw std::runtime_error("Install "+id+" first.");
                            waiting=true;break;
                        }
                        if (!r->loaded) throw std::runtime_error("Enable or repair "+r->title+" first.");
                        if (!range.empty() && !inRange(r->version,range))
                            throw std::runtime_error("Needs "+r->title+" "+range+"; installed "+r->version+".");
                    }
                    if (waiting) { ++it;continue; }
                    loadPackage(p,root/p.id,info,out);
                } catch (const std::exception& e) {
                    p.reason=e.what();
                    std::cerr<<"Studio plugin "<<p.id<<" disabled: "<<e.what()<<'\n';
                }
                out.push_back(std::move(p));it=pending.erase(it);progress=true;
            }
        }
        for (auto& [p,info]:pending) { p.reason="Circular plugin requirement.";out.push_back(std::move(p)); }
        return out;
    }();
    return list;
}
const Package* loadedPackage(const std::string& id) {
    for (const auto& p:packages()) if (p.id==id && p.loaded) return &p;
    return nullptr;
}
const Package* packageForOp(const std::string& op) {
    for (const auto& p:packages())
        if (p.loaded) for (const auto& o:p.operations.items()) if (o.getStr("name")==op) return &p;
    return nullptr;
}
// ------------------------------------------------------------------ trusted UI runtime (P2)
// A trusted aiverse-studio-plugin-1 package with entry.ui runs its module in Studio's page through activate(studio).
// Unlike native modules it is read from disk on every request, so installing, updating, enabling or disabling one
// takes effect without a restart. Its native module, if any, still loads at start.
struct UiPlugin { std::string id,version,title,reason,trust; bool native=false; Json info; std::vector<std::string> permissions; Json ops=Json::array(); };
// Operations a UI plugin implements in JS (contributes.ops): {name, description, schema}, names under the plugin's
// own prefix (id with '-' as '_'). They run in the plugin's Studio page; the agent link routes calls there (P5).
Json uiOperations(const std::string& id, const Json& info) {
    auto out=Json::array();
    const auto& list=info["contributes"]["ops"];
    if (list.isNull()) return out;
    if (!list.isArray() || list.size()>32) throw std::runtime_error("Invalid plugin operations");
    std::string prefix=id;
    std::replace(prefix.begin(),prefix.end(),'-','_');
    std::set<std::string> seen;
    for (const auto& op:list.items()) {
        const auto name=op.getStr("name");
        const auto& schema=op["schema"];
        if (!op.isObject() || !opName(name) || name.rfind(prefix+"_",0)!=0 || !seen.insert(name).second ||
            !op["description"].isString() || op.getStr("description").size()>1024 || !(schema.isNull() || schema.isObject()))
            throw std::runtime_error("Invalid plugin operation: "+name);
        auto item=Json::object();
        item.set("name",Json::string(name));
        item.set("description",Json::string(op.getStr("description")));
        if (schema.isObject()) item.set("schema",schema);
        else { auto any=Json::object(); any.set("type",Json::string("object")); item.set("schema",std::move(any)); }
        out.push(std::move(item));
    }
    return out;
}
// Permissions the user accepted at installation (state.json) that the package still declares.
std::vector<std::string> acceptedPermissions(const fs::path& root, const std::string& id, const Json& info) {
    std::set<std::string> declared;
    for (const auto& p:info["permissions"].items()) if (p.isString()) declared.insert(p.str());
    std::vector<std::string> out;
    try {
        const auto state=Json::parse(read(root/"state.json",256<<10));
        for (const auto& p:state["permissions"][id].items())
            if (p.isString() && declared.count(p.str())) out.push_back(p.str());
    } catch (const std::exception&) {}
    return out;
}
std::string versionOf(const fs::path& dir) {
    for (const char* name:{"plugin.json","panel.json"})
        if (fs::is_regular_file(dir/name)) return Json::parse(read(dir/name,64<<10)).getStr("version");
    return {};
}
std::string titleOf(const fs::path& dir) {
    try {
        for (const char* name:{"plugin.json","panel.json"})
            if (fs::is_regular_file(dir/name)) {
                const auto t=Json::parse(read(dir/name,64<<10)).getStr("title");
                if (!t.empty()) return t;
            }
    } catch (const std::exception&) {}
    return titleFromId(dir.filename().string());
}
// An installed aiverse-studio-plugin-1 package with a native module for this machine.
bool hasNativeModule(const std::string& id) {
    try {
        const auto info=Json::parse(read(pluginRoot()/id/"plugin.json",64<<10));
        return info.getStr("abi")==kPluginAbi && !info["entry"]["native"].getStr(hostTarget()).empty();
    } catch (const std::exception&) { return false; }
}
// Every installed UI plugin (trusted runs in the page, sandboxed in an isolated frame); reason is empty when it may run.
std::vector<UiPlugin> uiPlugins() {
    std::vector<UiPlugin> out;
    const auto root=pluginRoot();
    std::error_code ec;
    if (!root.is_absolute() || !fs::is_directory(root,ec)) return out;
    const auto disabled=disabledPlugins(root);
    std::vector<std::string> ids;
    for (const auto& entry:fs::directory_iterator(root,ec)) {
        const auto id=entry.path().filename().string();
        if (entry.is_directory() && !entry.is_symlink() && pluginId(id) && fs::is_regular_file(entry.path()/"plugin.json",ec))
            ids.push_back(id);
    }
    std::sort(ids.begin(),ids.end());
    for (const auto& id:ids) {
        UiPlugin u;u.id=id;u.title=titleFromId(id);
        try {
            u.info=Json::parse(read(root/id/"plugin.json",64<<10));
            u.trust=u.info.getStr("trust");
            if (u.info.getStr("abi")!=kPluginAbi || u.info.getStr("id")!=id || (u.trust!="trusted" && u.trust!="sandboxed") ||
                u.info["entry"].getStr("ui").empty()) continue;
            u.version=u.info.getStr("version");
            semver(u.version);
            if (!u.info.getStr("title").empty()) u.title=u.info.getStr("title");
            u.native=!u.info["entry"]["native"].getStr(hostTarget()).empty();
            if (u.trust=="sandboxed") u.permissions=acceptedPermissions(root,id,u.info);
            if (u.native && u.trust!="trusted") u.reason="A native module needs trust: trusted";
            if (disabled.count(id)) continue;  // a disabled plugin is not listed at all
            if (safeMode()) u.reason="Safe mode: plugins are off for this session.";
            if (u.reason.empty()) checkPluginApi(u.info);
            if (u.reason.empty()) u.ops=uiOperations(id,u.info);
            for (const auto& [req,range]:requirements(u.info)) {
                if (!u.reason.empty()) break;
                if (!fs::is_directory(root/req)) u.reason="Install "+req+" first.";
                else if (disabled.count(req)) u.reason="Enable "+req+" first.";
                else if (fs::is_regular_file(root/req/"plugin.json"))
                    checkPluginApi(Json::parse(read(root/req/"plugin.json",64<<10)));
                if (u.reason.empty() && !range.empty() && !inRange(versionOf(root/req),range))
                    u.reason="Needs "+titleOf(root/req)+" "+range+"; installed "+versionOf(root/req)+".";
            }
            if (u.reason.empty()) {  // damaged files show up in the list, not only when the module is requested
                verifiedFile(root/id,u.info,u.info["entry"].getStr("ui"),4<<20);
                if (!u.info["entry"].getStr("style").empty()) verifiedFile(root/id,u.info,u.info["entry"].getStr("style"),1<<20);
            }
            if (u.reason.empty() && u.native) {  // trusted only
                // Native code loads at start: report why it failed then, or ask for a restart after a change.
                const auto at=std::find_if(packages().begin(),packages().end(),[&](const Package& p){return p.id==id;});
                const bool tried=at!=packages().end() && at->version==u.version && at->reason!="Disabled in Plugin Manager.";
                if (tried && !at->loaded) u.reason=at->reason;
                else if (!tried) u.reason="Restart Studio to load this plugin's native code.";
            }
        } catch (const std::exception& e) { u.reason=e.what(); }
        out.push_back(std::move(u));
    }
    return out;
}
}
bool dependentStudioOp(const std::string& op) {
    const auto* p=packageForOp(op);
    return p && p->projectScoped;
}
Json dependentStudioPanel(const std::string& id) {
    const auto* p=loadedPackage(id);
    if(!p || p->script.empty() || !p->windows.size()) throw std::runtime_error("Plugin unavailable");
    auto panel=Json::object();
    panel.set("script",Json::string(p->script));
    panel.set("style",Json::string(p->style));
    return panel;
}
Json studioPluginExtension(const std::string& panel) {
    for (const auto& p:packages())
        if (p.loaded && !p.script.empty() && p.extends.count(panel)) {
            auto web=Json::object();
            web.set("script",Json::string(p.script));
            web.set("style",Json::string(p.style));
            return web;
        }
    return {};
}
// Names registered by registerStudioPlugins for JS plugin operations.
std::set<std::string>& uiOpNames() { static std::set<std::string> names; return names; }
bool studioPluginUiOpRegistered(const std::string& name) { return uiOpNames().count(name)>0; }
std::string studioPluginUiOp(const std::string& name) {
    if (!opName(name)) return {};
    for (const auto& u:uiPlugins()) {
        if (!u.reason.empty()) continue;
        for (const auto& op:u.ops.items()) if (op.getStr("name")==name) return u.id;
    }
    return {};
}
void registerStudioPlugins(Workspace& ws) {
    // JS operations of UI plugins: listed for MCP, answered only through the Studio agent link while the plugin runs.
    for (const auto& u:uiPlugins()) {
        if (!u.reason.empty()) continue;
        for (const auto& op:u.ops.items()) {
            const auto name=op.getStr("name");
            if (std::any_of(ws.ops().begin(),ws.ops().end(),[&](const auto& o){return o.name==name;})) {
                std::cerr<<"Studio plugin "<<u.id<<": operation "<<name<<" already exists\n";
                continue;
            }
            const auto title=u.title;
            uiOpNames().insert(name);
            ws.registerOp({name,op.getStr("description"),op["schema"],[name,title](const Json&)->Json{
                auto e=Json::object();
                e.set("error",Json::string(name+" runs in the "+title+" plugin inside Studio: open Studio with the plugin enabled."));
                return e;
            },false,true});
        }
    }
    for (const auto& package:packages()) {
        if (!package.invoke) continue;
        for (const auto& op:package.operations.items()) {
            auto name=op.getStr("name");
            // A plugin never replaces an engine operation or another plugin's.
            if (std::any_of(ws.ops().begin(),ws.ops().end(),[&](const auto& o){return o.name==name;})) {
                std::cerr<<"Studio plugin "<<package.id<<": operation "<<name<<" already exists\n";
                continue;
            }
            const PluginRequest invoke=package.invoke;
            ws.registerOp({name,op.getStr("description"),op["schema"],[&ws,name,invoke](const Json& args){
                return call(invoke,name,ws.project.dir,args.dump());
            }});
        }
    }
}
namespace {
bool pluginId(const std::string& id) {
    if (id.size()<2 || id.size()>63 || id[0]=='-') return false;
    for (char c:id) if (!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-')) return false;
    return true;
}
bool windowId(const std::string& id) {
    if (id.empty() || id.size()>32 || id[0]=='-' || id[0]=='_') return false;
    for (char c:id) if (!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_')) return false;
    return true;
}
bool htmlFile(const std::string& name) {
    if (name.size()<6 || name.size()>64 || name.find("..")!=std::string::npos || name.substr(name.size()-5)!=".html") return false;
    for (char c:name) if (!(std::isalnum(static_cast<unsigned char>(c))||c=='-'||c=='_'||c=='.')) return false;
    return true;
}
// Windows declared by an aiverse-panel-1 manifest. Without "windows" the package has one: panel.html.
Json panelWindows(const Json& info) {
    auto out=Json::array();
    if (!info.has("windows")) {
        auto w=Json::object();
        w.set("id",Json::string("main"));w.set("title",Json::string(info.getStr("title")));
        w.set("file",Json::string("panel.html"));w.set("sha256",Json::string(info.getStr("sha256")));
        if (info.has("titles")) w.set("titles",info["titles"]);
        out.push(std::move(w));
        return out;
    }
    for (const auto& w:info["windows"].items())
        if (windowId(w.getStr("id")) && htmlFile(w.getStr("file")) && w.getStr("sha256").size()==64) out.push(w);
    return out;
}
Json installedPanel(const std::string& id) {
    auto root=pluginRoot();
    if (!root.is_absolute() || !pluginId(id)) throw std::runtime_error("Plugin unavailable");
    const auto dir=root/id;
    if (fs::is_symlink(dir) || !fs::is_directory(dir)) throw std::runtime_error("Plugin is not installed");
    auto info=Json::parse(read(dir/"panel.json",64<<10));
    if (info.getStr("id")!=id || info.getStr("abi")!="aiverse-panel-1") throw std::runtime_error("Incompatible panel package");
    return info;
}
}

Json studioPluginWindows() {
    auto out=Json::array();
    auto root=pluginRoot();
    std::error_code ec;
    if (!root.is_absolute() || !fs::is_directory(root,ec)) return out;
    std::vector<std::string> ids;
    for (const auto& entry:fs::directory_iterator(root,ec))
        if (entry.is_directory() && !entry.is_symlink() && pluginId(entry.path().filename().string()))
            ids.push_back(entry.path().filename().string());
    std::sort(ids.begin(),ids.end());
    const auto disabled=disabledPlugins(root);
    const auto runtime=uiPlugins();
    auto add=[&](const std::string& id,const Json& w,const char* kind,bool ready,const std::string& reason){
        auto item=Json::object();
        item.set("panel",Json::string("plugin:"+id+"/"+w.getStr("id")));
        item.set("plugin",Json::string(id));
        item.set("window",Json::string(w.getStr("id")));
        item.set("title",Json::string(w.getStr("title").empty() ? id : w.getStr("title")));
        if (w["titles"].isObject()) item.set("titles",w["titles"]);
        item.set("kind",Json::string(kind));
        item.set("ready",Json::fromBool(ready));
        item.set("reason",Json::string(reason));
        out.push(std::move(item));
    };
    for (const auto& id:ids) {
        if (disabled.count(id)) continue;  // a disabled plugin adds no windows
        try {
            if (fs::is_regular_file(root/id/"panel.json")) {
                const auto windows=panelWindows(installedPanel(id));
                for (const auto& w:windows.items()) add(id,w,"html",true,"");
            } else if (const auto ui=std::find_if(runtime.begin(),runtime.end(),[&](const UiPlugin& u){return u.id==id;});
                       ui!=runtime.end()) {
                // Trusted UI plugins: the page's plugin runtime renders these windows; no restart unless native code changed.
                for (const auto& w:ui->info["contributes"]["windows"].items())
                    if (windowId(w.getStr("id"))) add(id,w,"plugin",ui->reason.empty(),ui->reason);
            } else if (fs::is_regular_file(root/id/"plugin.json")) {
                // Native packages load at start: a package installed or enabled later waits for a restart.
                const auto loaded=std::find_if(packages().begin(),packages().end(),[&](const Package& p){return p.id==id;});
                if (loaded!=packages().end() && loaded->loaded) {
                    for (const auto& w:loaded->windows.items())
                        if (windowId(w.getStr("id"))) add(id,w,"extension",true,"");
                    continue;
                }
                const auto info=Json::parse(read(root/id/"plugin.json",64<<10));
                Json windows=Json::array();
                if (info.getStr("abi")==kPluginAbi) windows=info["contributes"]["windows"];
                else if (info.getStr("abi")=="aiverse-studio-1") {
                    auto w=Json::object();
                    w.set("id",Json::string("main"));w.set("title",Json::string(info.getStr("title",titleFromId(id))));
                    windows.push(std::move(w));
                }
                const std::string reason=loaded==packages().end() || loaded->reason=="Disabled in Plugin Manager." ?
                    "Restart Studio to load this plugin." : loaded->reason+" Then restart Studio.";
                for (const auto& w:windows.items()) if (windowId(w.getStr("id"))) add(id,w,"extension",false,reason);
            }
        } catch (const std::exception& e) {
            std::cerr<<"Plugin window skipped: "<<e.what()<<'\n';
        }
    }
    return out;
}

Json studioPluginWindow(const std::string& plugin, const std::string& window) {
    const auto info=installedPanel(plugin);
    const auto windows=panelWindows(info);
    for (const auto& w:windows.items()) {
        if (w.getStr("id")!=window) continue;
        auto bytes=read(pluginRoot()/plugin/w.getStr("file"),64<<20);
        auto digest=pack::sha256(bytes.data(),bytes.size());
        if (pack::toHex(digest.data(),digest.size())!=w.getStr("sha256"))
            throw std::runtime_error("Damaged plugin file: "+w.getStr("file")+". Reinstall it in Plugin Manager.");
        auto out=Json::object();
        out.set("html",Json::string(std::move(bytes)));
        out.set("version",Json::string(info.getStr("version")));
        return out;
    }
    throw std::runtime_error("Unknown plugin window");
}

Json manageStudioPlugins(const std::string& engineDir, const std::string& action, const std::string& id) {
    if (action=="progress") {
        // Read while an install runs on another worker: the manager writes this file, no Python is started.
        auto out=Json::object();
        out.set("active",Json::fromBool(false));
        try {
            const auto root=pluginRoot();
            const auto file=root/".downloads"/"progress.json";
            std::error_code ec;
            const auto age=fs::file_time_type::clock::now()-fs::last_write_time(file,ec);
            if (root.is_absolute() && !ec && age<std::chrono::seconds(30)) {
                const auto state=Json::parse(read(file,4096));
                if (pluginId(state.getStr("id"))) {
                    out.set("active",Json::fromBool(true));
                    out.set("id",Json::string(state.getStr("id")));
                    const auto phase=state.getStr("phase");
                    out.set("phase",Json::string(phase=="install"||phase=="connect" ? phase : "download"));
                    out.set("received",Json::number(std::max<int64_t>(0,state.getInt("received"))));
                    out.set("total",Json::number(std::max<int64_t>(0,state.getInt("total"))));
                }
            }
        } catch (const std::exception&) {}  // between writes or after the install: no progress to show
        return out;
    }
    static const std::set<std::string> actions{"status","refresh","install","update","remove","enable","disable",
                                               "devmode_on","devmode_off","install_local","reload_local"};
    if (!actions.count(action)) throw std::runtime_error("Unknown plugin action");
    // install_local (Dev mode) passes the plugin folder, an absolute path on this computer, in place of an id.
    const bool local=action=="install_local";
    const bool targeted=!local&&action!="status"&&action!="refresh"&&action!="devmode_on"&&action!="devmode_off";
    if (targeted && !pluginId(id)) throw std::runtime_error("Invalid plugin id");
    if (local && (id.empty() || id.size()>4096 || id.find_first_of("\r\n")!=std::string::npos || !fs::path(id).is_absolute()))
        throw std::runtime_error("Choose the plugin folder by its full path");
    const std::string tool="tools/studio-plugins/manager.py";
    fs::path root(engineDir);
    // Standalone Studio and its MCP have tools next to the executable, or in the app resources on macOS.
    auto bundled=platform::hostExecutablePath(nullptr).parent_path();
#ifdef __APPLE__
    bundled=bundled.parent_path()/"Resources";
#endif
    if (bundled.is_absolute() && fs::is_regular_file(bundled/tool)) root=bundled;
    if (!root.is_absolute()) throw std::runtime_error("Missing Studio installation directory");
    std::vector<std::string> args{action};
    if (targeted || local) args.push_back(id);
    auto result=runPythonJsonTool(root.string(),tool,args);
    // Running versions: native packages stay loaded until restart; HTML panels reload on open.
    auto plugins=Json::array();
    const auto listed=result["plugins"];
    for (auto plugin:listed.items()) {
        const auto pid=plugin.getStr("id");
        const bool enabled=plugin.getBool("enabled");
        const std::string wanted=enabled ? plugin.getStr("installed") : "";
        const auto* running=loadedPackage(pid);
        // HTML panels and trusted UI plugins without native code apply at once; native code waits for a restart.
        const bool hot=plugin.getStr("kind")=="panel" || (plugin.getStr("kind")=="plugin" && !hasNativeModule(pid));
        const std::string active=hot ? wanted : running ? running->version : "";
        plugin.set("active",Json::string(active));
        plugin.set("restart",Json::fromBool(plugin.getStr("kind")!="panel" && !plugin.getStr("kind").empty() && active!=wanted));
        if (running && !running->extends.empty()) {
            auto extends=Json::array();
            for (const auto& panel:running->extends) extends.push(Json::string(panel));
            plugin.set("extends",std::move(extends));
        }
        auto loader=std::find_if(packages().begin(),packages().end(),[&](const Package& p){return p.id==pid;});
        if (enabled && !running && loader!=packages().end() && loader->reason!="Disabled in Plugin Manager.")
            plugin.set("loadError",Json::string(loader->reason));
        plugins.push(std::move(plugin));
    }
    result.set("plugins",std::move(plugins));
    result.set("windows",studioPluginWindows());
    return result;
}

namespace {
struct PageState { std::string version, state, error; };
std::mutex pageStatesMutex;
std::map<std::string,PageState> pageStates;
}

void setStudioPluginPageStates(const Json& plugins) {
    std::map<std::string,PageState> next;
    if (plugins.isArray())
        for (const auto& p:plugins.items()) {
            const auto id=p.getStr("id"), state=p.getStr("state");
            if (!pluginId(id) || (state!="running" && state!="failed" && state!="skipped" && state!="off")) continue;
            next[id]=PageState{p.getStr("version").substr(0,64),state,p.getStr("error").substr(0,1024)};
            if (next.size()>=256) break;
        }
    std::lock_guard<std::mutex> lock(pageStatesMutex);
    pageStates=std::move(next);
}

static std::string uiRevision(const UiPlugin& plugin) {
    const auto& info=plugin.info;
    const auto& entry=info["entry"];
    return info["files"].getStr(entry.getStr("ui"))+":"+info["files"].getStr(entry.getStr("style"))+
           ":"+info.getStr("minApiVersion");
}

Json studioPluginRuntime() {
    std::map<std::string,PageState> page;
    { std::lock_guard<std::mutex> lock(pageStatesMutex); page=pageStates; }
    auto out=Json::object();
    out.set("safeMode",Json::fromBool(safeMode()));
    auto list=Json::array();
    for (const auto& u:uiPlugins()) {
        auto item=Json::object();
        item.set("id",Json::string(u.id));
        item.set("version",Json::string(u.version));
        // A Dev mode reload may change the API contract without changing the script or package version.
        item.set("revision",Json::string(uiRevision(u)));
        item.set("engineApiVersion",Json::string(kApiVersionString));
        if (u.info.has("minApiVersion")) item.set("minApiVersion",Json::string(u.info.getStr("minApiVersion")));
        item.set("title",Json::string(u.title));
        item.set("ready",Json::fromBool(u.reason.empty()));
        item.set("reason",Json::string(u.reason));
        item.set("native",Json::fromBool(u.native));
        item.set("trust",Json::string(u.trust));
        auto permissions=Json::array();
        for (const auto& p:u.permissions) permissions.push(Json::string(p));
        item.set("permissions",std::move(permissions));
        auto ops=Json::array();
        for (const auto& op:u.ops.items()) ops.push(Json::string(op.getStr("name")));
        item.set("ops",std::move(ops));
        // "ready" means the package can load; "page" is what activate(studio) did in the Studio page, when known.
        if (const auto p=page.find(u.id); p!=page.end() && p->second.version==u.version) {
            auto state=Json::object();
            state.set("state",Json::string(p->second.state));
            state.set("error",Json::string(p->second.error));
            item.set("page",std::move(state));
        }
        list.push(std::move(item));
    }
    out.set("plugins",std::move(list));
    return out;
}

Json studioPluginModule(const std::string& id) {
    if (!pluginId(id)) throw std::runtime_error("Invalid plugin id");
    for (const auto& u:uiPlugins()) {
        if (u.id!=id) continue;
        if (!u.reason.empty()) throw std::runtime_error(u.reason);
        const auto dir=pluginRoot()/id;
        auto out=Json::object();
        out.set("version",Json::string(u.version));
        out.set("revision",Json::string(uiRevision(u)));
        out.set("script",Json::string(verifiedFile(dir,u.info,u.info["entry"].getStr("ui"),4<<20)));
        const auto style=u.info["entry"].getStr("style");
        out.set("style",Json::string(style.empty() ? std::string() : verifiedFile(dir,u.info,style,1<<20)));
        return out;
    }
    throw std::runtime_error("Not an installed, enabled plugin with a UI module");
}

}
