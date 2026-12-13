#pragma once
#include <string_view>

namespace aiverse::studio {

// Studio's web views allow exactly one main-frame document (the bundled shell). Sandboxed Studio plugins
// (pluginSandbox.ts) run in child frames whose document is an inline `srcdoc`, which the engine loads by
// navigating that frame to about:srcdoc (its initial document is about:blank). Child frames may load only those
// two inline documents: never a remote page, a file or another app URL. Main-frame checks stay separate.
inline bool studioChildFrameUrlAllowed(std::string_view url) {
    return url == "about:srcdoc" || url == "about:blank";
}

} // namespace aiverse::studio
