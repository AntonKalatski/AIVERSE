#pragma once
// Moved to SPATIUM (engine/spatial/GraphSearch.h, stage 45). Navigation code keeps using aiverse::nav names.
#include "engine/spatial/GraphSearch.h"
namespace aiverse::nav {
using spatial::GraphEdge;
using spatial::GraphRoute;
using spatial::GraphFlow;
using spatial::findGraphAStar;
using spatial::findGraphDijkstra;
using spatial::buildGraphFlow;
namespace graph_detail = spatial::graph_detail;
} // namespace aiverse::nav
