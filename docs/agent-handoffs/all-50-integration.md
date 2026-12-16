# 5.0 integration on 16 December

The integration branch codex/all50-stages-integrated starts with main
482ab96959bd21b7e2f6d0530452719a6f6ff656. The combined source at
35be0608a1 includes the following work, with site reconciliation at
27ebb359c57780d262b58d94c6ba1c724aac234b.

- Studio, migration, API and file-based motion input 761ebe9b56.
- Shared client, network clock, staged PULSE, audio and CI work e3ac5359c8.
- Scans, XR and REEL 9d9e9b93ff.
- LIQUA and the optical demo 0f62592132.
- MARKUP 12862caa3e.
- Physical sky cdfa37b9a5 and terrain cover 1846360c3e.
- ECS, native and Lua queries 0098372f80.
- Renderer passes, GENESIS and the shared site feed e83e8d39a9.

The CMake and SIMD changes retain the navigation and neighbour cases.
Renderer3DSubmission.cpp strips the main-view flag when tapping geometry.
Renderer3D.cpp keeps main-view filtering on the colour path. ScriptEngine
commits entity data in scripts and retains the main scripts.flush system
at the tick boundary. The combined registry retains separate feature
owners and the feed has been regenerated from the entry and system data.

The owner explicitly moved testing after the push. Earlier focused
reports describe their own revisions. No complete test run is claimed
for this combination. The pre-integration Mac quick was stopped after
HTTP and library isolation failures. Those two cases passed on repeat
on the earlier candidate, not on this final tree. Run the full Mac
quick, feature gates and main CI on the landing revision. Verify site
publication with the pinned LIQUA demo. Device and platform coverage,
native module lifecycle and E7 presentation ownership remain open.
No release tag or package publication is part of this integration.
