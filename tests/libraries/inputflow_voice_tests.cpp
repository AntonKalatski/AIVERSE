// InputFlow voice: grammar, numbers, normalization, pulses through Actions/contexts/consumption, refusal paths,
// local users and JSON asset round trip of Device::Voice controls.
#include "engine/platform/InputFlow.h"
#include <cstdlib>
#include <iostream>
namespace ei = aiverse::lib::gameplay::inputflow;
namespace conf = aiverse::platform::inputflow_config;
#define CHECK(x) do { if (!(x)) { std::cerr << "InputFlow voice failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)

static bool fired(std::span<const ei::ActionEvent> events, const char *action, float *value = nullptr) {
    for (auto &e : events)
        if (e.action == action && e.phase == ei::Phase::Triggered) { if (value) *value = e.value.x; return true; }
    return false;
}

int main() {
    // Normalization: case, punctuation, Cyrillic and ё.
    CHECK(ei::normalizeSpeech("  Use, 2 GLOVES!! ") == "use 2 gloves");
    CHECK(ei::normalizeSpeech("Списать ДВЕ Ёлки.") == "списать две елки");
    CHECK(ei::normalizeSpeech("") == "");

    ei::VoiceGrammar g;
    std::string err;
    CHECK(g.add({7, "stock_use", {"use {qty:number} {item:text}", "списать {qty:number} {item:text}"}}, &err));
    CHECK(g.add({8, "call_nurse", {"call nurse", "вызвать медсестру"}}, &err));
    CHECK(g.add({9, "room", {"go to room {n:number}"}}, &err));
    CHECK(!g.add({7, "dup", {"x"}}, &err) && err.find("duplicate") != std::string::npos);
    CHECK(!g.add({10, "bad", {"say {x:colour}"}}, &err));
    CHECK(!g.add({11, "bad2", {"{rest:text} please"}}, &err));
    CHECK(!g.add({5000, "range", {"x"}}, &err));
    CHECK(!g.add({12, "empty", {}}, &err));

    auto m = g.match("Use 2 gloves M");
    CHECK(m && m->id == 7 && m->value == 2 && m->slots.at("item") == "gloves m" && m->slots.at("qty") == "2");
    m = g.match("списать двадцать пять масок");
    CHECK(m && m->value == 25 && m->slots.at("item") == "масок");
    m = g.match("use twelve syringes");
    CHECK(m && m->value == 12);
    CHECK(g.match("Call nurse!") && g.match("Call nurse!")->value == 1);
    CHECK(g.match("вызвать медсестру")->id == 8);
    CHECK(!g.match("call nurse now"));        // whole utterance must match
    CHECK(!g.match("use some gloves"));        // number slot required
    CHECK(!g.match("use 3"));                  // text slot needs a word
    CHECK(g.match("go to room 204")->value == 204);

    // Voice controls are ordinary InputFlow controls: actions, contexts and consumption apply.
    ei::InputFlow input;
    CHECK(input.defineAction({"UseStock", ei::ValueType::Axis1D}));
    CHECK(input.defineAction({"CallNurse", ei::ValueType::Boolean}));
    CHECK(input.defineAction({"ModalCall", ei::ValueType::Boolean}));
    ei::InputContext game{"Gameplay"};
    game.bind("UseStock", {ei::Device::Voice, 7, 0});
    game.bind("CallNurse", {ei::Device::Voice, 8, 0});
    game.bind("CallNurse", {ei::Device::Keyboard, 20, 0});
    CHECK(input.registerContext(game));
    ei::InputContext modal{"Modal"};
    modal.bind("ModalCall", {ei::Device::Voice, 8, 0});
    CHECK(input.registerContext(modal));
    input.activateContext("Gameplay", 0);

    ei::VoiceInput voice(input, g, 0.6f, 0);
    float v = 0;
    CHECK(voice.heard("use 3 gloves", 0.9f, false) == ei::VoiceStatus::Partial);
    CHECK(!fired(input.update(0.016f), "UseStock"));
    CHECK(voice.heard("use 3 gloves", 0.4f, true) == ei::VoiceStatus::LowConfidence);
    CHECK(!fired(input.update(0.016f), "UseStock"));
    CHECK(voice.heard("bake a cake", 0.9f, true) == ei::VoiceStatus::NoMatch);
    CHECK(voice.heard("use 3 gloves", 0.9f, true) == ei::VoiceStatus::Matched);
    CHECK(fired(input.update(0.016f), "UseStock", &v) && v == 3);
    CHECK(voice.last(7) && voice.last(7)->slots.at("item") == "gloves");
    CHECK(!fired(input.update(0.016f), "UseStock"));   // one-frame pulse

    // A higher-priority modal context consumes the voice control.
    input.activateContext("Modal", 10);
    voice.heard("call nurse", 1, true);
    auto events = input.update(0.016f);
    CHECK(fired(events, "ModalCall") && !fired(events, "CallNurse"));
    input.deactivateContext("Modal");

    // Unavailable microphone and canceled utterances inject nothing, even with a pulse pending.
    voice.heard("call nurse", 1, true);
    CHECK(voice.canceled() == ei::VoiceStatus::Canceled);
    CHECK(!fired(input.update(0.016f), "CallNurse"));
    CHECK(voice.unavailable() == ei::VoiceStatus::Unavailable);
    CHECK(!fired(input.update(0.016f), "CallNurse"));
    voice.heard("call nurse", 1, true);
    CHECK(fired(input.update(0.016f), "CallNurse"));

    // Local users: user 1's voice does not drive user 0's mapping; rebinding moves an Action to another command.
    ei::VoiceInput second(input, g, 0.6f, 1);
    second.heard("call nurse", 1, true);
    CHECK(!fired(input.update(0.016f), "CallNurse"));
    CHECK(input.rebind("Gameplay", 2, {ei::Device::Voice, 9, 0}));
    voice.heard("go to room 5", 1, true);
    CHECK(fired(input.update(0.016f), "CallNurse"));

    // JSON assets: voice controls take the integer command id and a local user index 0..3.
    const auto asset = aiverse::Json::parse(R"({"version":1,"actions":[{"name":"CallNurse","type":"bool"}],
      "contexts":[{"name":"Ward","priority":0,"active":true,"mappings":[{"id":1,"action":"CallNurse","control":{"device":"voice","code":8,"deviceIndex":1}}]}]})");
    conf::Asset parsed;
    CHECK(conf::readAsset(asset, parsed, &err));
    const auto &c = parsed.contexts[0].context.mappings[0].control;
    CHECK(c.device == ei::Device::Voice && c.code == 8 && c.deviceIndex == 1);
    conf::Asset again;
    CHECK(conf::readAsset(conf::writeAsset(parsed), again, &err) && again.contexts[0].context.mappings[0].control == c);
    CHECK(!conf::readAsset(aiverse::Json::parse(R"({"version":1,"actions":[{"name":"A","type":"bool"}],
      "contexts":[{"name":"W","priority":0,"active":true,"mappings":[{"id":1,"action":"A","control":{"device":"voice","code":"call"}}]}]})"), parsed, &err));
    CHECK(!conf::readAsset(aiverse::Json::parse(R"({"version":1,"actions":[{"name":"A","type":"bool"}],
      "contexts":[{"name":"W","priority":0,"active":true,"mappings":[{"id":1,"action":"A","control":{"device":"voice","code":8,"deviceIndex":4}}]}]})"), parsed, &err));
    std::cout << "InputFlow voice: grammar, numbers, pulses, contexts, refusals, local users, rebinding, JSON passed\n";
    return 0;
}
