// Full definitions of the GameClient members that GameClient.h only forward-declares (they are held
// through Indirect<T>, build memory). GameClient.cpp includes this; another client unit includes only
// the headers of the members it actually uses (a unit that touches view_ includes GameView.h, ...).
#pragma once
#include "GameClient.h"
#include "ClientFx.h"
#include "ClientMinimap.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/Prisma.h"
#include "engine/render/PrismaVolumes.h"
#include "engine/render/CameraClientAdapter.h"
#include "engine/view/CameraModelSnapshot.h"
#include "engine/view/TextureGraphGpuOwner.h"
#include "engine/world/WorldScene.h"
#include "engine/world/PhysisNatureRuntime.h"
#include "engine/world/TerraWeaveHorizonFrameTimingBridge.h"
#include "engine/view/ModelPreview.h"
#include "engine/view/game/GameView.h"
#include "engine/view/game/GamePortrait.h"
#include "engine/view/game/RegionSwipe.h"
#include "engine/view/game/EntityActionControls.h"
#include "engine/view/game/GameViewParts.h"
