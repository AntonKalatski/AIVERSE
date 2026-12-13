# VSM Stage 26 — GPU page-table exclusion and recovery fixture

Source 39313f0a. Branch feature/virtual-sun-shadow-maps.

Extended tests/render/sun_vsm_depth_atlas_gpu.cpp using the actual persistent depth atlas and RGBA8 table readback. Two existing resident pages provide nonvacuous precondition. Exclude an interior footprint of A, assert A loses mapping and B remains byte-identical; verify no jobs for blocked A, removal of exclusion alone cannot resurrect it, scheduled replacement remains unmapped until fence-qualified publication, and recovery preserves B. Readback callback owns shared result storage. Existing test verifies actual D32 depth and PCF before this new sequence. The new sequence tests a single atlas; split renderer residency fixture from Stage 25 does not yet read both tables or pixels. No changes to production renderer in this stage. Updated lighting agent and skill docs; manifest/catalog generation not run.

NOT RUN: compile, CTest, Metal/Vulkan, catalog audit. No local checkout/build. Next: split GPU table/pixel acceptance, production composite host integration, page-local STRATA and deformable/vegetation parity. Main unchanged.
