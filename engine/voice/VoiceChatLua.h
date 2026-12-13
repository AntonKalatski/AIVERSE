// Lua table `voice` for the UI / client Lua state (never the simulation): the game's own voice UI, settings screens
// and scripted moments (a cutscene mutes voice, a squad screen whispers to a teammate).
//
//   voice.available()                       true while a voice session is running
//   voice.mode() / voice.setMode(m)         "open" | "ptt" | "muted"
//   voice.pushToTalk(held)                  for on-screen PTT buttons (keys and pads go through InputFlow Voice.PushToTalk)
//   voice.channel() / voice.setChannel(c)   "all" | "team" | "proximity" | "direct" | custom number >= 16
//   voice.talking() / voice.micLevel()      the local player transmits now / microphone level in dBFS
//   voice.speakers()                        { {id=, speaking=, level=, channel=, muted=, volume=, positional=}, ... }
//   voice.mute(id, on) / voice.block(id, on) / voice.whisper(id | 0)
//   voice.setVolume(id, v) (0..2) / voice.setOutputVolume(v) (0..1)
//   voice.permission() -> "unknown" | "asking" | "granted" | "denied";  voice.requestPermission()
//   voice.saveSettings() -> string;  voice.loadSettings(text) -> bool
//
// `session` is asked on every call, so the table survives the session starting and stopping (nil -> available() false,
// other calls do nothing and return nil/false).
#pragma once
#include <functional>

typedef struct lua_State lua_State;

namespace aiverse::voice {
class VoiceChat;
void openVoiceLua(lua_State* L, std::function<VoiceChat*()> session);
} // namespace aiverse::voice
