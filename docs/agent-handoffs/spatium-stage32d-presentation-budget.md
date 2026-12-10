# SPATIUM Stage 32D — device presentation admission

Task #341. Code commit 3cfe66891dbc1ea4fb3caa54208920a805eda3af; previous 9350dc07.

GpuPresentationWorkBudget.h: owner-thread Device logical per-frame budget; 16 items, 1024 command slots, 262144 estimated source-node visits, 131072 range-pair comparisons. Exact frame/fence accounting; no refund after refusal or partial encode of an accepted group. GeometryScene queues only after reserving the whole source group; accepted/denied counters added. Gfx.h exposes the shared budget. CMake registers spatium_presentation_work_budget. Manifest and migration ledger updated.

Actual evidence: standalone GCC and Clang -std=c++20 -O2 -Wall -Wextra -Werror -pedantic and Clang ASan/UBSan compiled and ran PASS (3/3). Exact tested Git blobs header 243c9e9c6ef96ef9804eef9a10c278f875a5a236, test 70621e3d5eaaf0d7c7ab426cad3d41cb20e439c9 matched committed content. Linux, no xcrun; git ls-remote exit128 DNS failure. Full CMake, CTest, native renderer/Metal, catalog checks and performance NOT RUN.

Limits: logical admission, not physical GPU time, memory, in-flight cap or mask maintenance bound. Applies to explicit GeometryScene adapter only; direct diagnostic probe API not charged. No automatic capacity reduction or production enablement. Next bind measured admission to exact workload and independently accepted build; native scene lifecycle and multi-scene budget acceptance remain pending. No main merge.
