# SPATIUM Stage 29B — exact Metal ICB execution probe

Task #341. Branch feature/aiv341_spatium. Previous handoff 72a446ce.

## Delivered
- `StrataGpuCulling.h/.cpp` (93517e47, ff29c587): `ownsVerifiedMetalSelection` verifies exact current-frame/fence/device selector slot, range/counter handles, metadata, actual maintenance route, single instance identity/transform and pass. Only verified-negative Metal single-instance encodes publish this receipt; reset on slot reuse. It is not a raster or production certificate.
- `StrataMetalIcbInstanceRows.h` (baff93ee): repeat a caller-owned exact finite 36-float instance record for 2–256 command slots; first 16 floats must exactly match selected world transform. Source slots are sequential; rejection preserves output. Existing native Metal ICB uses slot ordinal as base instance, so repeated rows preserve pose and tint for each selected cluster.
- `StrataMetalIcbProbe.h` (1fc3c377): explicit diagnostic owner of three fence-retained private command/status slots. Strict shared pooled preflight, exact selection receipt, verified argument conversion, existing RHI prepare/finish and one-shot execute; current source/metadata/revision, original index range, transform, pass and instance record revalidated before execution. Partial attempts keep fence reservation. Caller owns pipeline/material/uniform bindings and source lifetime. No raw ICB token or command handles exported; no Renderer3D production integration.
- `tests/render/strata_metal_parity.cpp` (7988883f): additional opt-in native texture-free instance shader raster probe compares original direct draw, selected ICB, overflow fallback ICB and outside/empty ICB in separate frames. Tests forged capacity, mismatching row/view, one-shot execution. Existing ordinary fixture remains 41 expected readbacks, ICB mode 45. CMake (d2dc734f) adds opt-in `AIVERSE_SPATIUM_METAL_ICB_PROBE_TESTS` within existing native Metal suite, CTest `strata_metal_spatium_icb_probe` with explicit existing experimental ICB flags. Authored, not executed.
- `tests/libraries/spatium_metal_icb_instance_rows.cpp` (9afcc6db): CPU fixture exhaustively checks 255 legal capacities, every copied row/source slot, wrong transform, NaN/Inf and illegal capacities preserving output. CMake registered.
- Feature manifest/policy, STRATA documentation/skill updated (df57534f, c6373701, 67499046, 3ad6f9ed).

## Actual verification
- Reconstructed exact two Git blobs in /tmp/spatium29b. `git hash-object` matched StrataMetalIcbInstanceRows.h 5bd423dda8cca51be782bad6d557e3e938258dd6 and spatium_metal_icb_instance_rows.cpp 8c259bf98b956f4086ca7e1b3e1969839957ec2b.
- GCC and Clang `-std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I.` builds and runs PASS; Clang `-std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -I.` PASS; zero sanitizer reports. 3/3 isolated CPU runs.
- Actual `git ls-remote --heads https://github.com/chromealex/AIVERSE.git refs/heads/feature/aiv341_spatium` exited 128: Could not resolve host github.com. Linux environment; xcrun unavailable.
- Full checkout, native header graph/CMake compilation, MSL, native ICB execution, raster parity, physical timings and catalog generate/check/list not performed. Native fixture assertions describe expected outcomes, not observed PASS results.

## Remaining limits / next
This is a backend acceptance probe, not production admission: the caller binds the actual render state; no PBR, multi-material, auxiliary view or production Renderer3D integration. One probe per owner/frame, 2–256 command slots. Native Metal fixture must compile and execute on actual hardware before production activation. Next integrate the existing renderer's exact `packModelInstance` and PBR ICB pipeline/material binding with exclusive fallback, then native image parity and measured cost; preserve default-off. No merge to main.
