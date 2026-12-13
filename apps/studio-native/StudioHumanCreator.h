// Human Creator facade of the native Studio (docs/vivid.md § Layers and the Human Creator facade).
// StudioSession routes every studio.human* request to StudioSession::dispatchHuman (StudioHumanCreator.cpp);
// this header holds the state that facade owns. It is the only Studio session unit that includes VIVID
// authoring headers, so the Human Creator surface can move to a catalog plugin without touching
// StudioSession (tools/layers/subsystems.json checks the boundary).
#pragma once
#include "engine/character/vivid/HumanCreatorWorkbench.h"
#include "engine/data/Json.h"
#include <future>
#include <map>
#include <string>

namespace aiverse::studio {

struct StudioHumanCreatorState {
    vivid::HumanCreatorWorkbench creator;
    std::map<std::string, Json> wardrobeInfoCache;   // humanWardrobeInfo by path+mtime
    std::future<Json> build;
    // MetaHuman adapter runs off the UI thread (large exports take seconds).
    std::future<Json> metaHumanJob;
    std::string metaHumanKey;
    Json metaHumanResult;
};

}  // namespace aiverse::studio
