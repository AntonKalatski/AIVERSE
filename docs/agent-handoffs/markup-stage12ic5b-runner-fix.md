# MARKUP Stage 12I-C5B — fix focused acceptance archive

Branch feature/markup-completion, PR #342.
Base and failing runner revision c7f13168397c3ee856b6131bbea7a10f08b8d180.

Actual user macOS run reached npm install and stopped at TypeScript typecheck: ProjectPanel.tsx imports ../../../../editor/core/type-blocks.json, but the focused runner's git archive only included apps/studio-web and the branding PNG. The JSON file exists at apps/editor/core/type-blocks.json in the same commit (blob b571a0ba14ae758d4c0896b50c222c27cede9e17). TS18046 on block is downstream of the unresolved module.

Fix: tools/markup-stage12-mac.sh archives the tracked schema alongside the existing web assets from the pinned source SHA, preserving the original repository-relative layout, and verifies its presence before npm. No change to ProjectPanel or schema types; no copied or generated schema. Manifest records the actual failure rather than a pass.

Verification: inspected exact source revision, import path, tsconfig resolveJsonModule, tracked schema and archive command through GitHub. Corrected full macOS build, full TypeScript, CMake/CTest, Metal, catalog and strict feature gate have not been run here. Next: pull and rerun the corrected runner with the existing external BUILD_ROOT. No main integration.
