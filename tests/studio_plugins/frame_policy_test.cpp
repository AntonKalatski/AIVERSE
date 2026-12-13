#include "apps/studio-native/StudioFramePolicy.h"
#include <cstdio>

int main() {
    using aiverse::studio::studioChildFrameUrlAllowed;
    int failures = 0;
    auto expect = [&](bool ok, const char* what) { if (!ok) { std::printf("FAIL %s\n", what); ++failures; } };
    expect(studioChildFrameUrlAllowed("about:srcdoc"), "srcdoc frame allowed");
    expect(studioChildFrameUrlAllowed("about:blank"), "initial blank frame allowed");
    expect(!studioChildFrameUrlAllowed("about:srcdoc#x"), "decorated srcdoc refused");
    expect(!studioChildFrameUrlAllowed("aiverse-studio://shell/index.html"), "shell in a child frame refused");
    expect(!studioChildFrameUrlAllowed("https://example.com/"), "remote page refused");
    expect(!studioChildFrameUrlAllowed("file:///x.html"), "file refused");
    expect(!studioChildFrameUrlAllowed("data:text/html,x"), "data document refused");
    expect(!studioChildFrameUrlAllowed("javascript:alert(1)"), "javascript URL refused");
    expect(!studioChildFrameUrlAllowed(""), "empty refused");
    if (failures) return 1;
    std::printf("PASS studio frame policy: child frames load only about:srcdoc/about:blank\n");
    return 0;
}
