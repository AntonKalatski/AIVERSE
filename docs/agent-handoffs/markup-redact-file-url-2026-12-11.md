# MARKUP — redaction of local file URLs (check on main)

Stage commit: 6b0425c7b2555a74b0f0d4e531bad2f68f9f14d8 on branch claude/project-thread-c97vtr, based on main 0d6a8c0c.

Changed: engine/markup/MarkupRedact.h, tests/markup/markup_redact.cpp, docs/markup.md (Stage 7A).

Bug: `scrubText` did not scrub `file:///Users/<name>/...` or `file:///C:/Users/...`, because the path after the scheme does not start a token; Copy for agent, Save bundle and Send to Agent could leak the username and local folders. It also rewrote `https://user@host/...` as `https:[email]`, against the documented "URLs are kept". Fix: paths right after `file://` or `file:///` are scrubbed (`file://[path]`); a `//` authority after a scheme colon is not treated as an e-mail.

Evidence (Linux x64, GCC 13, Debug, ASan+UBSan, compiled directly from the CMake sources): 24 portable markup CTest sources pass, markup_redact with 5 new checks passes; the new checks abort on the previous header. markup_repro built via CMake (Debug, tests on) passes. Studio web: markup node tests (scene 50, history 10) and `tsc --noEmit` pass. Agent Bridge pytest 40 pass; audit_markup PASS with the pinned MCP SDK.

Known gaps, not fixed: a path containing spaces is only scrubbed up to the first space (documented). `@/Users/...` and `{/Users/...}` are not token starts. GCC 13 with ASan and -Werror reports a false maybe-uninitialized in StudioMarkupCapture.h `take()` (std::exchange on optional); plain -O0/-O2 builds are clean.

Not run: Mac quick gate, Metal/Vulkan opaque replay, interactive acceptance (docs/markup-interactive-acceptance.md), device runs. Next: Mac quick gate on merged main.
