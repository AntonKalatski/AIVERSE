// Strategic map tools for agents (agent-mech stage 5, TB): load a campaign map of provinces and armies, give
// orders, let bots play turns, fight battles auto-resolved or simulated on the game's own rules. The state lives
// in the workspace process; strategic_save writes it to the project. See engine/game/Strategic.h.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <stdexcept>
#include "Workspace.h"
#include "ProjectDocumentJournal.h"
#include "engine/game/Strategic.h"

namespace aiverse::editor {

namespace fs = std::filesystem;
using strategic::StrategicGame;

struct StrategicCampaignSession {
    std::string project;
    uint64_t lifetime{},generation{};
    StrategicGame game;
};
namespace {
Json str(const std::string& s) { return Json::string(s); }
StrategicCampaignSession* campaign(Workspace& ws){
    auto* s=ws.strategicCampaign.get();
    return s&&s->project==ws.project.dir&&s->lifetime==ws.projectLifetime()?s:nullptr;
}
StrategicGame& game(Workspace& ws) {
    const auto s=campaign(ws);
    if(!s)throw std::runtime_error("no strategic map loaded for this project lifetime (strategic_load)");
    return s->game;
}
std::string campaignToken(Workspace& ws){
    const auto* s=campaign(ws);
    const auto prefix=std::to_string(ws.projectLifetime())+":";
    return s?prefix+std::to_string(s->generation)+":"+std::to_string(strategic::campaignChecksum(s->game)):prefix+"absent";
}
void installCampaign(Workspace& ws,StrategicGame g){
    const auto* old=campaign(ws);
    if(old&&old->generation==UINT64_MAX)throw std::runtime_error("Campaign generation exhausted");
    const auto generation=old?old->generation+1:1;
    ws.strategicCampaign=std::make_shared<StrategicCampaignSession>(StrategicCampaignSession{
        ws.project.dir,ws.projectLifetime(),generation,std::move(g)});
}
Json loadCampaignDefinition(Workspace& ws,const Json& p){
    if(ws.project.dir.empty())throw std::runtime_error("Open a project first");
    if(p.has("text")){
        if(!p["text"].isString())throw std::runtime_error("Expected campaign JSON text");
        const auto text=p.getStr("text");
        if(text.size()>8u*1024u*1024u)throw std::runtime_error("Campaign JSON exceeds 8 MiB");
        const auto def=Json::parse(text);
        if(!def.isObject())throw std::runtime_error("Expected campaign object");
        return def;
    }
    if(p["def"].isObject())return p["def"];
    const auto file=p.getStr("file","strategic.json");
    if(!file.ends_with(".json"))throw std::runtime_error("Expected project-relative campaign JSON");
    const auto path=project_file_detail::safeTarget(fs::canonical(ws.project.dir),file);
    if(fs::file_size(path)>8u*1024u*1024u)throw std::runtime_error("Campaign JSON exceeds 8 MiB");
    return Json::parseFile(path.string());
}
Json campaignView(Workspace& ws){
    auto out=Json::object();out.set("ok",Json::fromBool(true));
    out.set("token",str(campaignToken(ws)));
    const auto* s=campaign(ws);
    out.set("available",Json::fromBool(s!=nullptr));
    if(s){
        const auto& g=s->game;
        const auto state=strategic::campaignToJson(g);
        // The native serializer retains exact integer lexemes. Never rebuild a save from a JS projection.
        out.set("saveText",str(state.dump(2)));
        out.set("state",state);out.set("diplomacy",strategic::campaignDiplomacyView(g));
        out.set("canBotPlay",Json::fromBool(strategic::campaignCanBotPlay(g, strategic::campaignCurrent(g))));
    }
    return out;
}
Json summary(const StrategicGame& g) {
    Json r = Json::object();
    r.set("turn", Json::number(int64_t(strategic::campaignTurn(g))));
    r.set("current", Json::number(int64_t(strategic::campaignCurrent(g))));
    r.set("winner", Json::number(int64_t(strategic::campaignWinner(g))));
    Json owners = Json::object();
    for (auto& p : strategic::campaignProvinces(g)) owners.set(p.id, Json::number(int64_t(p.owner)));
    r.set("owners", owners);
    r.set("armies", Json::number(int64_t(strategic::campaignArmies(g).size())));
    r.set("battles", Json::number(int64_t(strategic::campaignBattles(g).size())));
    const auto state=strategic::campaignToJson(g);if(state.has("diplomacy"))r.set("diplomacy",state["diplomacy"]);
    r.set("summary", str("Ход " + std::to_string(strategic::campaignTurn(g)) + ", ходит игрок " + std::to_string(strategic::campaignCurrent(g)) +
                         (strategic::campaignWinner(g) ? ", победил игрок " + std::to_string(strategic::campaignWinner(g)) : "")));
    return r;
}
} // namespace

void registerStrategicOps(Workspace& ws) {
    ws.registerOp({"strategic_load",
        "Load a strategic (campaign) map for the open game: provinces {id, adj, owner, income, pos, terrain}, armies {owner, at, "
        "units: {type: count}}, players, start resources, recruit costs, movesPerTurn, battle {mode: auto|simulate, seconds, size}. "
        "'file' (project-relative, e.g. strategic.json) or 'def' inline. Battles use the game's rules.json.",
        Json::parse(R"({"properties": {"file": {"type": "string"}, "def": {"type": "object"}, "seed": {"type": "integer"}}})"),
        [&ws](const Json& p) {
            const auto def=loadCampaignDefinition(ws,p);
            installCampaign(ws,strategic::campaignCreate(def,ws.project.rulesJson,uint64_t(p.getInt("seed",1))));
            return summary(game(ws));
        }});
    ws.registerOp({"strategic_campaign_state",
        "Read current project-lifetime campaign, exact command token, canonical save JSON and detached diplomacy projection.",
        Json::parse("{}"),[&ws](const Json&){return campaignView(ws);}});
    ws.registerOp({"strategic_campaign_apply",
        "Apply an explicit campaign operation against the reviewed state token. Load file/inline, queue diplomacy, end current turn or play one authorized bot turn. No project file write or live Play mutation.",
        Json::parse(R"({"type":"object","properties":{"expectedToken":{"type":"string"},"confirmed":{"type":"boolean"},"action":{"type":"string","enum":["load","diplomacy","endTurn","botTurn"]},"file":{"type":"string"},"def":{"type":"object"},"text":{"type":"string","description":"Exact native campaign JSON text; preserves 64-bit integers"},"order":{"type":"object"}},"required":["expectedToken","confirmed","action"],"additionalProperties":false})"),
        [&ws](const Json& p){
            using strategic::CampaignDiplomacy;
            CampaignDiplomacy::keys(p,{"expectedToken","confirmed","action","file","def","text","order"});
            if(ws.project.dir.empty()||p["confirmed"].type()!=Json::Type::Bool||!p.getBool("confirmed")||
               p.getStr("expectedToken")!=campaignToken(ws))throw std::runtime_error("Campaign changed; refresh and review before applying");
            const auto action=p.getStr("action");
            if(action=="load"){
                const int sources=int(p.has("file"))+int(p.has("def"))+int(p.has("text"));
                if(p.has("order")||sources!=1||
                   (p.has("file")&&!p["file"].isString())||(p.has("def")&&!p["def"].isObject())||
                   (p.has("text")&&!p["text"].isString()))
                    throw std::runtime_error("Select exactly one campaign source");
                const auto def=loadCampaignDefinition(ws,p);
                installCampaign(ws,strategic::campaignCreate(def,ws.project.rulesJson));
            }else{
                if(p.has("file")||p.has("def")||p.has("text")||(p.has("order")!=(action=="diplomacy")))
                    throw std::runtime_error("Unexpected campaign operation parameters");
                auto staged=game(ws);
                std::string error;const auto player=strategic::campaignCurrent(staged);
                if(action=="diplomacy"){
                    if(!strategic::campaignDiplomaticOrder(staged, player,p["order"],&error))throw std::runtime_error(error);
                }else if(action=="endTurn"){
                    if(!strategic::campaignEndTurn(staged, player,&error))throw std::runtime_error(error);
                }else if(action=="botTurn"){
                    if(!strategic::campaignCanBotPlay(staged, player))throw std::runtime_error("Current seat is not an autonomous faction");
                    const auto round=strategic::campaignTurn(staged);strategic::campaignBotTurn(staged, player);
                    if(strategic::campaignCurrent(staged)==player&&strategic::campaignTurn(staged)==round&&!strategic::campaignWinner(staged))
                        throw std::runtime_error("Bot could not finish its turn");
                }else throw std::runtime_error("Unknown campaign action");
                installCampaign(ws,std::move(staged));
            }
            return campaignView(ws);
        }});
    ws.registerOp({"strategic_state", "The whole strategic state: provinces with owners, armies with units and strength, treasury, battle log.",
        Json::parse("{}"), [&ws](const Json&) { Json r = strategic::campaignToJson(game(ws)); r.set("checksum", Json::number(int64_t(strategic::campaignChecksum(game(ws)) & 0x7FFFFFFFFFFFull))); return r; }});
    ws.registerOp({"strategic_order",
        "Give an order for the current player (or 'player'): {\"move\": {\"army\": id, \"to\": province}} (an enemy army there means a "
        "battle), {\"recruit\": {\"province\", \"type\", \"count\"}}, or {\"end_turn\": true}.",
        Json::parse(R"({"properties": {"player": {"type": "integer"}, "move": {"type": "object"}, "recruit": {"type": "object"}, "end_turn": {"type": "boolean"}}})"),
        [&ws](const Json& p) {
            StrategicGame& g = game(ws);
            const int player = int(p.getInt("player", strategic::campaignCurrent(g)));
            std::string err;
            const size_t battles = strategic::campaignBattles(g).size();
            bool ok = true;
            if (p["move"].isObject()) {
                const int to = strategic::campaignFindProvince(g, p["move"].getStr("to"));
                ok = strategic::campaignMove(g, player, int(p["move"].getInt("army")), to, &err);
            } else if (p["recruit"].isObject()) {
                ok = strategic::campaignRecruit(g, player, strategic::campaignFindProvince(g, p["recruit"].getStr("province")), p["recruit"].getStr("type"), int(p["recruit"].getInt("count", 1)), &err);
            } else if (p.getBool("end_turn")) {
                ok = strategic::campaignEndTurn(g, player, &err);
            } else throw std::runtime_error("give move, recruit or end_turn");
            if (!ok) throw std::runtime_error(err);
            if(auto* s=campaign(ws);s&&s->generation!=UINT64_MAX)++s->generation;
            Json r = summary(g);
            if (strategic::campaignBattles(g).size() > battles) r.set("battle", strategic::campaignToJson(g)["battles"][strategic::campaignBattles(g).size() - 1]);
            return r;
        }});
    ws.registerOp({"strategic_diplomacy",
        "Queue an explicit campaign treaty order for the current seat. Actions offer, accept, reject, cancel, break, war, deal, endDeal; offer/break support peace, nonAggression, openBorders, tradePact, alliance or vassal. Deal items specify giver, resource, amount and perRound; duration counts installments including signing. Vassal offer requires subject-to-lord recurring tribute items. One ready request commits at round wrap. Consent must come from the recipient; no caller-supplied forceAccept.",
        Json::parse(R"({"type":"object","properties":{"player":{"type":"integer"},"action":{"type":"string","enum":["offer","accept","reject","cancel","break","war","deal","endDeal"]},"other":{"type":"integer"},"treaty":{"type":"string","enum":["peace","nonAggression","openBorders","tradePact","alliance","vassal"]},"duration":{"type":"integer","minimum":0,"maximum":100},"items":{"type":"array","maxItems":32,"items":{"type":"object","properties":{"giver":{"type":"integer"},"resource":{"type":"string"},"amount":{"type":"integer","minimum":0,"maximum":1000000},"perRound":{"type":"integer","minimum":0,"maximum":1000000}},"required":["giver","resource"],"additionalProperties":false}}},"required":["action","other"],"additionalProperties":false})"),
        [&ws](const Json& p){
            StrategicGame& g=game(ws);
            strategic::CampaignDiplomacy::keys(p,{"player","action","other","treaty","items","duration"});
            const int player=p.has("player")?int(strategic::CampaignDiplomacy::integer(p["player"],1,16)):strategic::campaignCurrent(g);
            auto order=p;order.erase("player");std::string err;
            if(!strategic::campaignDiplomaticOrder(g, player,order,&err))throw std::runtime_error(err);
            if(auto* s=campaign(ws);s&&s->generation!=UINT64_MAX)++s->generation;
            return summary(g);
        }});
    ws.registerOp({"strategic_bots",
        "Bots play 'turns' player turns (default 10) for 'players' (default: all). 'battle': auto | simulate (play every battle on "
        "the RTS simulation with bots; slower). Returns the battles fought and the result.",
        Json::parse(R"({"properties": {"turns": {"type": "integer"}, "players": {"type": "array"}, "battle": {"type": "string"}}})"),
        [&ws](const Json& p) {
            StrategicGame& g = game(ws);
            if (p.has("battle")) {
                const std::string m = p.getStr("battle");
                if (m != "auto" && m != "simulate") throw std::runtime_error("battle: auto or simulate");
                strategic::campaignState(g).battleMode = m;
            }
            std::vector<int> who;
            for (auto& x : p["players"].items()) who.push_back(int(x.integer(0)));
            const size_t b0 = strategic::campaignBattles(g).size();
            const int turns = int(p.getInt("turns", 10));
            for (int k = 0; k < turns && !strategic::campaignWinner(g); ++k) {
                const int cur = strategic::campaignCurrent(g);
                if(!strategic::campaignCanBotPlay(g, cur)||(!who.empty()&&std::find(who.begin(),who.end(),cur)==who.end()))break;
                const auto round=strategic::campaignTurn(g);strategic::campaignBotTurn(g, cur);
                if(strategic::campaignCurrent(g)==cur&&strategic::campaignTurn(g)==round&&!strategic::campaignWinner(g))throw std::runtime_error("Strategic bot could not finish its turn");
            }
            if(auto* s=campaign(ws);s&&s->generation!=UINT64_MAX)++s->generation;
            Json r = summary(g);
            Json bl = Json::array();
            Json all = strategic::campaignToJson(g)["battles"];
            for (size_t i = b0; i < all.size(); ++i) bl.push(all[i]);
            r.set("newBattles", bl);
            return r;
        }});
    ws.registerOp({"strategic_battle_map",
        "The RTS map of the battle the army 'army' would fight by moving to province 'to' (attacker = player 1 on the left). "
        "Save it with map_save / play it in the Game window, then report the result with strategic_order as usual (auto) or "
        "use battle mode simulate.",
        Json::parse(R"({"properties": {"army": {"type": "integer"}, "to": {"type": "string"}}, "required": ["army", "to"]})"),
        [&ws](const Json& p) {
            StrategicGame& g = game(ws);
            const int to = strategic::campaignFindProvince(g, p.getStr("to"));
            if (to < 0) throw std::runtime_error("unknown province");
            const std::vector<strategic::Army> armies = strategic::campaignArmies(g);
            const strategic::Army* a = nullptr;
            const strategic::Army* d = nullptr;
            for (auto& x : armies) if (x.id == int(p.getInt("army"))) a = &x;
            if (!a) throw std::runtime_error("no such army");
            if(!strategic::campaignMayConquerProvince(g, a->owner,to))throw std::runtime_error("No hostile battle permitted by diplomacy");
            for (auto& x : armies) if (x.at == to && x.owner != a->owner) d = &x;
            if (!d) throw std::runtime_error("no enemy army there");
            Json r = Json::object();
            r.set("map", strategic::campaignBattleMap(g, *a, *d, to));
            return r;
        }});
    ws.registerOp({"strategic_save", "Write the strategic state to the project ('file', default strategic_save.json); strategic_load reads it back.",
        Json::parse(R"({"properties": {"file": {"type": "string"}}})"), [&ws](const Json& p) {
            if (ws.project.dir.empty()) throw std::runtime_error("no game is open (open_game)");
            const std::string f = p.getStr("file", "strategic_save.json");
            std::ofstream(fs::path(ws.project.dir) / f) << strategic::campaignToJson(game(ws)).dump(2);
            Json r = summary(game(ws));
            r.set("file", str(f));
            return r;
        }});
}

} // namespace aiverse::editor
