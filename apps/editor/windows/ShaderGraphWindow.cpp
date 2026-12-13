#include "../Editor.h"
#include "../EditorUtil.h"
#include "../EditorEngineText.h"
#include "ShaderGraphPreview.h"
#include "engine/render/graph/ShaderGraph.h"
#include <algorithm>
#include <map>

namespace aiverse::editor {
class ShaderGraphWindow : public EditorWindow {
public:
    ~ShaderGraphWindow() override { retirePreview(); }
    const char* id() const override {return "shader_graph";}
    const char* title() const override {return "Shader Graph";}
    const char* group() const override {return "look";}
    const char* dockArea() const override {return "center";}
    bool openByDefault() const override {return false;}
    void update(Editor& ed,double dt) override {
        gpuResourceOwner_ = &ed.gpuResourceRetirement();
        if (!open && preview_ && preview_->activeDevice())
            retirePreview();
        time_+=dt;dt_=float(std::min(dt,0.05));
        if(!registered_) {
            ed.ws().registerOp({"shader_graph_preview","Open a graph in the node editor. Refuses to replace unsaved edits.",Json::parse(R"({"properties":{"name":{"type":"string"},"graph":{"type":"object"}}})"),[this,&ed](const Json& p){
                if(dirty_)throw std::runtime_error("save or discard the current graph first");
                Json g=p["graph"];const bool fromAsset=g.isNull();if(fromAsset) {auto r=ed.ws().call("shader_graph_get",p);if(r.has("error"))return r;g=r["graph"];}
                previewReady_=false;render::graph::compile(g);project_=ed.ws().project.dir;doc_=g;name_=p.getStr("name","untitled");saved_=doc_;expected_=fromAsset?g:Json();expectedName_=fromAsset?name_:std::string();undo_.clear();redo_.clear();selected_=0;retirePreview();
                ed.focusWindow(id());Json r=Json::object();r.set("ok",Json::fromBool(true));return r;
            },true});
            ed.ws().registerOp({"shader_graph_preview_status","Current graph preview GPU diagnostics (call after a rendered frame).",Json::object(),[this](const Json&) {
                Json r=Json::object();r.set("ready",Json::fromBool(previewReady_));r.set("diagnostic",Json::string(preview_->error));return r;
            },true});registered_=true;
        }
    }
    void draw(Editor& ed) override {
        auto tr=[&](const char* key){return engineText(ed.ws(),key);};
        if(ed.ws().project.dir.empty()){ui::hint(tr("shaderGraph.openProject").c_str());return;}
        if(project_!=ed.ws().project.dir) {
            if(!project_.empty() && dirty_) { // Keep an explicit draft per project while switching.
                drafts_[project_]={name_,doc_};originals_[project_]={expectedName_,expected_};
            }
            project_=ed.ws().project.dir;retirePreview();undo_.clear();redo_.clear();
            if(auto it=drafts_.find(project_);it!=drafts_.end()){name_=it->second.first;doc_=it->second.second;dirty_=true;expectedName_=originals_[project_].first;expected_=originals_[project_].second;}
            else {doc_=render::graph::makeDefault("material");name_="untitled";dirty_=false;expected_=Json();expectedName_.clear();}
            saved_=doc_;selected_=0;
        }
        ImGui::SetNextItemWidth(180);ui::inputString("##name",name_);ImGui::SameLine();
        if(ImGui::Button(tr("shaderGraph.save").c_str()))save(ed);
        ImGui::SameLine();ImGui::BeginDisabled(dirty_);
        if(ImGui::Button(tr("shaderGraph.load").c_str())) {Json p=Json::object();p.set("name",Json::string(name_));auto r=ed.ws().call("shader_graph_get",p);if(check(r)){doc_=saved_=r["graph"];expected_=saved_;expectedName_=name_;undo_.clear();redo_.clear();selected_=0;retirePreview();}}
        ImGui::SameLine();if(ImGui::Button(tr("shaderGraph.new").c_str())){doc_=render::graph::makeDefault(doc_.getStr("domain"));saved_=doc_;expected_=Json();expectedName_.clear();undo_.clear();redo_.clear();selected_=0;}
        ImGui::EndDisabled();ImGui::SameLine();
        if(ImGui::Button(tr("shaderGraph.undo").c_str())&&!undo_.empty()){redo_.push_back(doc_);doc_=undo_.back();undo_.pop_back();dirty_=true;}
        ImGui::SameLine();if(ImGui::Button(tr("shaderGraph.redo").c_str())&&!redo_.empty()){undo_.push_back(doc_);doc_=redo_.back();redo_.pop_back();dirty_=true;}
        if(dirty_){ImGui::SameLine();ImGui::TextUnformatted("*");ImGui::SameLine();if(ImGui::Button(tr("shaderGraph.discard").c_str())){doc_=saved_;dirty_=false;undo_.clear();redo_.clear();drafts_.erase(project_);}}
        const char* domains[]={"material","postfx","particle"};int domain=doc_.getStr("domain")=="postfx"?1:doc_.getStr("domain")=="particle"?2:0;
        ImGui::SetNextItemWidth(150);if(ImGui::Combo(tr("shaderGraph.domain").c_str(),&domain,domains,3)){remember();doc_.set("domain",Json::string(domains[domain]));if(domain)doc_.erase("minQuality");if(domain)for(auto k:{"roughness","metallic","emission","normal","vertexOffset","vertexNormal"})doc_.find("outputs")->erase(k);retirePreview();}
        if(domain==0) {
            ImGui::SameLine();ImGui::SetNextItemWidth(120);
            if(ImGui::BeginCombo(tr("shaderGraph.quality").c_str(),doc_.getStr("minQuality","low").c_str())) {
                for(auto q:{"low","medium","high"})if(ImGui::Selectable(q)){remember();doc_.set("minQuality",Json::string(q));}
                ImGui::EndCombo();
            }
        }
        ImGui::SetNextItemWidth(150);ui::inputHint("##node_search",tr("shaderGraph.search").c_str(),search_);
        ImGui::SameLine();ImGui::SetNextItemWidth(170);if(ImGui::BeginCombo(tr("shaderGraph.add").c_str(),"+")) {
            for(const auto& op:render::graph::catalog())if(render::graph::supports(op,doc_.getStr("domain")) && (search_.empty() || std::string(op.id).find(search_)!=std::string::npos))if(ImGui::Selectable(op.id))add(op);
            ImGui::EndCombo();
        }
        ImGui::TextWrapped("%s",tr("shaderGraph.help").c_str());
        const float side=290;
        ImGui::BeginChild("graph_canvas",ImVec2(std::max(200.f,ImGui::GetContentRegionAvail().x-side-12),0),ImGuiChildFlags_Borders,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
        canvas();ImGui::EndChild();ImGui::SameLine();
        ImGui::BeginChild("graph_properties",ImVec2(0,0));
        properties(ed);
        previewReady_=false;bool valid=true;
        try {render::graph::compile(doc_);}catch(const std::exception& e){valid=false;ui::callout(ui::Tone::Error,e.what());}
        if(valid) {
            // Any graph edit may replace materials, shaders, palettes, FX
            // pipelines or GPU textures. Keep the COMPLETE former preview
            // bundle alive until its last GPU submission completes.
            const std::string nextPreviewKey = ShaderGraphPreview::resourceKey(doc_);
            if (!previewKey_.empty() && previewKey_ != nextPreviewKey)
                retirePreview();
            previewKey_ = nextPreviewKey;
            const auto texture=preview_->render(ed,doc_,time_,dt_);previewReady_=texture.valid();
            if(texture.valid()){bool flip=ed.device().info().renderTargetFlipY;ImGui::Image(ImTextureRef(ImTextureID(texture.id)),ImVec2(192,192),ImVec2(0,flip?0:1),ImVec2(1,flip?1:0));}
            if(!preview_->error.empty())ui::callout(ui::Tone::Error,preview_->error);
        }
        ui::inputHint("##target",tr("shaderGraph.target").c_str(),target_);
        if(domain==2)ImGui::SetNextItemWidth(120);
        if(domain==2)ImGui::InputInt(tr("shaderGraph.emitter").c_str(),&emitter_);
        ImGui::BeginDisabled(!valid);
        if(ImGui::Button(tr("shaderGraph.apply").c_str())&&save(ed)) {
            Json p=Json::object();p.set("name",Json::string(name_));p.set("target",Json::string(target_));p.set("emitter",Json::number(int64_t(emitter_)));
            auto r=ed.ws().call("shader_graph_apply",p);if(check(r))message_=tr("shaderGraph.applied");
        }
        ImGui::EndDisabled();ImGui::TextWrapped("%s",tr("shaderGraph.snapshot").c_str());
        if(!message_.empty())ui::callout(error_?ui::Tone::Error:ui::Tone::Ok,message_);
        ImGui::EndChild();
    }
private:
    void retirePreview() {
        auto former = std::move(preview_);
        preview_ = std::make_shared<ShaderGraphPreview>();
        previewKey_.clear();
        previewReady_ = false;
        if (!former || !former->activeDevice()) return;
        if (!gpuResourceOwner_) {
            // Legacy standalone window: caller must ensure GPU idle.
            former->shutdown();
            return;
        }
        gfx::Device& device = *former->activeDevice();
        gpuResourceOwner_->retireOwned(device,
            [former=std::move(former)]() {
                former->shutdownAfterGpuCompletion();
            });
    }
    void remember(){if(undo_.size()>=64)undo_.erase(undo_.begin());undo_.push_back(doc_);redo_.clear();dirty_=true;}
    bool check(const Json& r){error_=r.has("error");message_=r.getStr("error");return !error_;}
    bool save(Editor& ed){Json p=Json::object();p.set("name",Json::string(name_));p.set("graph",doc_);if(expectedName_==name_&&expected_.isObject())p.set("expected",expected_);if(!check(ed.ws().call("shader_graph_set",p)))return false;saved_=doc_;expected_=doc_;expectedName_=name_;dirty_=false;drafts_.erase(project_);return true;}
    void add(const render::graph::Op& op) {
        if(doc_["nodes"].size()>=128)return;
        remember();Json n=Json::object();
        std::string id;int serial=1;do {id="node"+std::to_string(serial++);}while(std::any_of(doc_["nodes"].items().begin(),doc_["nodes"].items().end(),[&](auto& x){return x.getStr("id")==id;}));
        n.set("id",Json::string(id));n.set("op",Json::string(op.id));Json ins=Json::array();for(int i=0;i<op.inputs;++i)ins.push(doc_["nodes"][0]["id"]);n.set("inputs",ins);
        if(std::string(op.id)=="constant" || std::string(op.id)=="parameter")n.set("value",Json::parse("[0.2,0.6,1,1]"));
        if((std::string(op.id)=="sampleTexture" || std::string(op.id)=="sampleTextureLod"))n.set("texture",Json::string("textures/example.png"));
        if(std::string(op.id)=="parameter")n.set("name",Json::string(id));
        n.set("position",Json::parse("[220,120]"));doc_.find("nodes")->push(n);selected_=int(doc_["nodes"].size())-1;
    }
    void canvas() {
        const ImVec2 origin=ImGui::GetCursorScreenPos();const auto avail=ImGui::GetContentRegionAvail();auto* dl=ImGui::GetWindowDrawList();
        if(ImGui::IsWindowHovered()&&ImGui::IsMouseDragging(ImGuiMouseButton_Middle)){pan_.x+=ImGui::GetIO().MouseDelta.x;pan_.y+=ImGui::GetIO().MouseDelta.y;}
        for(float x=std::fmod(pan_.x,24.f);x<avail.x;x+=24)dl->AddLine({origin.x+x,origin.y},{origin.x+x,origin.y+avail.y},ImGui::GetColorU32(ImGuiCol_Border,0.3f));
        auto pos=[&](const Json& n){return ImVec2(origin.x+pan_.x+float(n["position"][0].toDouble()),origin.y+pan_.y+float(n["position"][1].toDouble()));};
        for(const auto& n:doc_["nodes"].items())for(size_t i=0;i<n["inputs"].size();++i)for(const auto& src:doc_["nodes"].items())if(src.getStr("id")==n["inputs"][i].str()) {
            auto a=pos(src),b=pos(n);a.x+=160;a.y+=16;b.y+=42+float(i)*22;
            dl->AddBezierCubic(a,{a.x+60,a.y},{b.x-60,b.y},b,ImGui::GetColorU32(ImGuiCol_PlotLines),2.f);
        }
        for(size_t index=0;index<doc_["nodes"].size();++index) {
            auto& n=doc_.find("nodes")->at(index);const auto p=pos(n);const float height=std::max(60.f,48.f+float(n["inputs"].size())*22.f);
            dl->AddRectFilled(p,{p.x+160,p.y+height},ImGui::GetColorU32(ImGuiCol_FrameBg),6);
            dl->AddRect(p,{p.x+160,p.y+height},ImGui::GetColorU32(int(index)==selected_?ImGuiCol_ButtonActive:ImGuiCol_Border),6);
            dl->AddText({p.x+8,p.y+8},ImGui::GetColorU32(ImGuiCol_Text),n.getStr("op").c_str());
            ImGui::PushID(int(index));ImGui::SetCursorScreenPos(p);ImGui::InvisibleButton("title",{146,30});
            if(ImGui::IsItemClicked())selected_=int(index);
            if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(0)){if(!draggingNode_){remember();draggingNode_=true;}auto position=n["position"];if(position.size()!=2)position=Json::parse("[0,0]");position.at(0)=Json::number(position[0].toDouble()+ImGui::GetIO().MouseDelta.x);position.at(1)=Json::number(position[1].toDouble()+ImGui::GetIO().MouseDelta.y);n.set("position",position);}
            ImGui::SetCursorScreenPos({p.x+150,p.y+6});ImGui::InvisibleButton("out",{20,20});dl->AddCircleFilled({p.x+160,p.y+16},5,ImGui::GetColorU32(ImGuiCol_PlotLines));if(ImGui::IsItemClicked())connecting_=n.getStr("id");
            for(size_t k=0;k<n["inputs"].size();++k){ImGui::PushID(int(k));ImVec2 pin{p.x,p.y+42+float(k)*22};ImGui::SetCursorScreenPos({pin.x-8,pin.y-8});ImGui::InvisibleButton("in",{18,18});dl->AddCircleFilled(pin,5,ImGui::GetColorU32(ImGuiCol_TextDisabled));dl->AddText({pin.x+12,pin.y-7},ImGui::GetColorU32(ImGuiCol_Text),std::to_string(k+1).c_str());if(ImGui::IsItemClicked()&&!connecting_.empty()){remember();n.find("inputs")->at(k)=Json::string(connecting_);connecting_.clear();}ImGui::PopID();}
            ImGui::PopID();
        }
        if(!ImGui::IsMouseDown(0))draggingNode_=false;
        if(ImGui::IsKeyPressed(ImGuiKey_Escape))connecting_.clear();
        ImGui::SetCursorScreenPos(origin);ImGui::Dummy(avail);
    }
    void properties(Editor& ed) {
        auto tr=[&](const char* key){return engineText(ed.ws(),key);};
        selected_=std::clamp(selected_,0,int(doc_["nodes"].size())-1);
        if(selected_>=0){auto& n=doc_.find("nodes")->at(size_t(selected_));ImGui::TextUnformatted(n.getStr("id").c_str());
            if(n.getStr("op")=="constant" || n.getStr("op")=="parameter") {
                const auto key=n.getStr("name",n.getStr("id"));
                const bool overrideValue=n.getStr("op")=="parameter" && doc_["parameters"].has(key);
                const auto& value=overrideValue?doc_["parameters"][key]:n["value"];
                float c[4];for(int i=0;i<4;++i)c[i]=float(value.isNumber()?value.toDouble():value[size_t(i)].toDouble());
                if(ImGui::DragFloat4(tr("shaderGraph.value").c_str(),c,.01f,-1000000,1000000)) {
                    remember();Json a=Json::array();for(float x:c)a.push(Json::number(double(x),6));
                    if(overrideValue)doc_.find("parameters")->set(key,a);else n.set("value",a);
                }
            }
            auto field=[&](const char* key,const char* label,const char* fallback) {
                std::string value=n.getStr(key,fallback);if(ui::inputString(tr(label).c_str(),value)){remember();n.set(key,Json::string(value));}
            };
            if(n.getStr("op")=="parameter")field("name","shaderGraph.parameter","parameter");
            if(n.getStr("op")=="swizzle")field("mask","shaderGraph.swizzle","rgba");
            if((n.getStr("op")=="sampleTexture" || n.getStr("op")=="sampleTextureLod")) {
                field("texture","shaderGraph.texture","");bool srgb=n.getBool("srgb");
                if(ImGui::Checkbox("sRGB",&srgb)){remember();n.set("srgb",Json::fromBool(srgb));}
            }
            for(size_t i=0;i<n["inputs"].size();++i){ImGui::PushID(int(i));if(ImGui::BeginCombo(tr("shaderGraph.input").c_str(),n["inputs"][i].str().c_str())){for(auto& src:doc_["nodes"].items())if(ImGui::Selectable(src.getStr("id").c_str())){remember();n.find("inputs")->at(i)=src["id"];}ImGui::EndCombo();}ImGui::PopID();}
            ImGui::BeginDisabled(doc_["nodes"].size()<=1);if(ImGui::Button(tr("shaderGraph.remove").c_str())){remember();doc_.find("nodes")->eraseAt(size_t(selected_));selected_=0;}ImGui::EndDisabled();
        }
        for(auto key:{"color","roughness","metallic","emission","normal","vertexOffset","vertexNormal"}) {
            if(doc_.getStr("domain")!="material"&&std::string(key)!="color")continue;
            if(ImGui::BeginCombo(key,doc_["outputs"][key].str("-").c_str())) {
                if(std::string(key)!="color"&&ImGui::Selectable("-")){remember();doc_.find("outputs")->erase(key);}
                for(auto& n:doc_["nodes"].items())if(ImGui::Selectable(n.getStr("id").c_str())){remember();doc_.find("outputs")->set(key,n["id"]);}
                ImGui::EndCombo();
            }
        }
    }
    Json doc_=render::graph::makeDefault("material"),saved_=doc_;std::vector<Json> undo_,redo_;
    std::map<std::string,std::pair<std::string,Json>> drafts_,originals_;
    Json expected_;std::string expectedName_;
    std::string project_,name_="untitled",target_,connecting_,message_,search_;int selected_=0,emitter_=0;
    bool dirty_=false,error_=false,registered_=false,previewReady_=false,draggingNode_=false;ImVec2 pan_{20,20};double time_=0;float dt_=0;
    std::shared_ptr<ShaderGraphPreview> preview_ =
        std::make_shared<ShaderGraphPreview>();
    render::GpuResourceRetirement* gpuResourceOwner_ = nullptr;
    std::string previewKey_;
};
AIVERSE_EDITOR_WINDOW(ShaderGraphWindow);
}
