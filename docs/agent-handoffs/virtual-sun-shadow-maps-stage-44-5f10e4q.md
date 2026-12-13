# Stage 44.5f10e4q — Bounded auxiliary alias retention

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `0ee2635b9522938d6472f49fa684c7c5982e8767`.
Implementation: `61f88b3f160080cd2b40e121f4a1e703b44ea6f3`.

- `engine/render/StrataPortableRender.h/.cpp`: add non-copyable ResidentViewPacketPool. Bounded by 128 live packets and 65,536 logical metadata records, configurable downward. Transfer a current packet only on success, monotonic non-reused tickets, current lookup excludes detached/expired packets, explicit CPU-detached acknowledgement, collection after real device-reported completed fence only on healthy device. Source identity query for owner retirement. GPU buffers and source lifetime remain external; the host must detach every CPU/cache consumer and drain before source shutdown/reload. Logical records are not a measured heap-byte cap. No GPU allocations or host activation.
- `tests/render/strata_portable.cpp`: recorder checks cap and record refusal, foreign-device refusal, ownership transfer, pending fence, unhealthy device, GPU-completed but CPU-attached retention, explicit detachment, source retention and stale/non-reused tickets.
- `docs/agents/strata.md`, `skills/visuals/aiverse-strata/SKILL.md`, `docs/devlog/systems.json`, `docs/features/virtual-sun-shadow-maps.json`: update contracts and evidence.

Verification: inspected source and exact anchors, parsed both JSON documents, reviewed commit diff and pushed without force. Compilation, CTest, native GPU, catalog and feature checker NOT RUN. The pool is a CPU lifetime building block, not integrated in GeometryScene/LENS yet. Existing ordinary and checked full-original draw routes unchanged. Main unchanged and not synchronized.

Next: native fixture and explicit renderer owner integration with bounded source/sidecar lifetime, cache detachment and exact receiver shader admission. Retain conventional fallback, do not release source buffers while any packet is retained. Production remains gated.
