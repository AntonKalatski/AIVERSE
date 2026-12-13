#include "AIControllers.h"

namespace aiverse::game {
namespace {
std::vector<AIControllerKind>& kinds() { static std::vector<AIControllerKind> k; return k; }
} // namespace

void registerAIController(AIControllerKind kind) {
    for (auto& k : kinds()) if (k.name == kind.name) { k = std::move(kind); return; }
    kinds().push_back(std::move(kind));
}

const AIControllerKind* findAIController(const std::string& name) {
    for (auto& k : kinds()) if (k.name == name) return &k;
    return nullptr;
}

std::vector<std::string> aiControllerNames() {
    std::vector<std::string> out{"builtin", "scripted"};
    for (auto& k : kinds()) out.push_back(k.name);
    return out;
}

} // namespace aiverse::game
