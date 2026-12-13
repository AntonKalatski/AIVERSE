// Native module entry of the Bunker Wars computer player. The module itself has no per-match state: linking it
// registers the AI controller kind "bw" (rules "ai": {"controller": "bw"}), see BwAI.cpp.
#include "engine/game/Native.h"

namespace {
class BwAIModule final : public aiverse::game::NativeModule {
public:
    void setup(aiverse::game::GameCore&, aiverse::Simulation&, aiverse::game::NativeState&, const aiverse::Json&) const override {}
};
}
std::unique_ptr<aiverse::game::NativeModule> createBwAIModule() { return std::make_unique<BwAIModule>(); }
