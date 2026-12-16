// Small helpers shared by the unit module implementation files (not part of the public API).
#pragma once
#include "GameCore.h"
#include "Progression.h"   // in-match progression hooks (rules "progression")
#include "Helpers.h"

namespace aiverse::game {
// Scheduling storage is installed once at script setup, before callbacks can run.
template<class T> T& scriptPart(World& w, const ScriptStore& st) {
    return st.scheduleSeat.valid() ? w.get<T>(st.scheduleSeat) : *w.resource<T>();
}
template<class T> const T& scriptPart(const World& w, const ScriptStore& st) {
    return st.scheduleSeat.valid() ? *w.tryGetConst<T>(st.scheduleSeat) : *w.resourceConst<T>();
}
// Declared access of GameCore's tick systems by system name (GameCoreAccess.cpp); throws for an unknown name.
SystemAccess coreSystemAccess(const std::string& name);
// Whether any gameplay data pool written by game code is in use (Save.cpp; saves then need version 18).
bool usesGameplayData(const World& w);
}
