# MARKUP Stage 12I-C8A — Clip sampling and payload bounds

Base 3c231a6296aefcc9a87b4b0132dfbd99b81b8970; branch feature/markup-completion; PR #342.

Downscale rounds output dimensions up to preserve partial right/bottom source boxes; factor still bounds longest side and never upscales. Reject nonfinite or negative capture time, oversized clip dimensions and disabled frame ring; sampling no longer requests readback for a disabled ring or invalid clock. Existing serial/time ordering and payload-byte accounting remain. These changes do not constitute measured GPU/CPU overhead or process memory acceptance.

Paths: engine/markup/MarkupClip.h, tests/markup/markup_clip.cpp, feature manifest.

Verification: source review and new odd-dimension, invalid time and disabled ring fixture checks authored, NOT RUN. No new test target or skill. Next: focused Mac CTest, actual scene capture/readback/clip cost and release baseline benchmark, catalog and strict readiness. Main unchanged.
