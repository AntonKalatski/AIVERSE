// Link stubs for building loader_test.cpp without the editor core (run_standalone.sh). CTest links the real core.
#include "apps/editor/core/Workspace.h"
#include "apps/editor/core/PackageTool.h"
namespace aiverse::editor {
void Workspace::registerOp(Op) {}
Json runPythonJsonTool(const std::string&, const std::string&, const std::vector<std::string>&) { return Json::object(); }
}
