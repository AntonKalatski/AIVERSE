# Gaussian scans G7 · 2026-12-16

Resumed claude/project-thread-gn64qd after checking its remote tip 0ca3cacdf1.
Merged origin/main by fast-forward to 7801d63e4ed630f5ea8826b25b5687ffc54d5609.
The earlier G6 work is present there. Plan and coverage live in docs/splats.md
and docs/features/gaussian-splat-scenes.json. The roadmap remains in progress.

Implement static glTF and GLB scan decoding using the engine JSON reader, base64
codec, shared glTF routines and SplatCloud. Cover valid files, scene traversal,
malformed attributes and bounds in the importer tests, and expose scan discovery
to the existing CLI and Studio/MCP paths. No ECS representation or save changes.
Implementation tests and CI not run at planning time.

## Static KHR_gaussian_splatting

Plan f386f339be47612e19fda4f3064280f6c39c2ec2. Implementation
b85f6a083606e2ccd4c90532fdb146fe0e07fbd3 on claude/project-thread-gn64qd.

`docs/evidence/gaussian-splat-scenes-g7-gltf.json` records the commands, SHA and
digest of the corresponding .log.txt. On Mac, splat_import, splat_project and
splat_scene passed 3/3. Built splatconv. Compiled ModelGltf.cpp, ClientSplats.cpp
and SplatOps.cpp with warnings as errors. Linked the focused MCP binary with
the rebuilt splat library, updated operations and available unchanged objects.
The registry found all seven tools. tests/render/splat_ops.py exercised them
including external buffer discovery and conversion to .aspl. Layer, skills,
twin and site checks passed. The first twin audit caught the missing import
exemption. Registered render.splat_gltf and repeated successfully.

No save migration. Rebuild API consumers for the new options member. See
docs/splats.md for supported static glTF features and rejected transforms.
Full merged-tree Mac quick, Studio visual acceptance, devices and CI remain
unverified. Next connect proxy data with the existing collision/navigation
owners and investigate bounded chunk reads. Feature acceptance stays open.

Changed implementation paths
- CMakeLists.txt
- apps/client/ClientSplats.cpp
- apps/editor/core/SplatOps.cpp
- apps/studio-web/src/panels/SplatPanel.tsx
- docs/features/gaussian-splat-scenes.json
- docs/splats.md
- engine/compute/ComputeTwinCatalog.h
- engine/render/GltfRead.h
- engine/render/ModelGltf.cpp
- engine/render/splat/SplatCloud.h
- engine/render/splat/SplatGltf.cpp
- engine/render/splat/SplatImport.cpp
- engine/render/splat/SplatImport.h
- skills/catalog.json
- skills/visuals/aiverse-splats/SKILL.md
- tests/render/splat_import.cpp
- tests/render/splat_ops.py
- tools/skills/catalog.py
- tools/splat/splatconv.cpp
