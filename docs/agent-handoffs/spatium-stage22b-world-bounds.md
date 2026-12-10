# SPATIUM stage 22B — staged cache and affine envelope

Task #341, branch feature/aiv341_spatium. Previous handoff bc6763ec.

## Delivered
- StrataGpuScene.h/.cpp: cached per-primitive unions of all validated cluster bounds during staging; lookup no longer scans nodes. Repeated stage requires exact immutable asset identity. Commits ad4171e7 and 0ed24e34.
- engine/spatial/AffineWorldBounds.h: checked column-major affine transform, interval extrema in double, magnitude-based padding and outward float rounding; invalid input leaves output untouched. Commit db1c60d5. Standalone helper, not wired to dispatch.

## Verification and limitations
GitHub contents writes succeeded. No native compile, tests, GPU acceptance or skill catalog checks run. CPU cache bytes are not separately reported by metadata stats. Affine bounds alone do not certify equivalence to the separately rounded legacy object-to-clip operation. No frustum certificate, lease receipt, dirty tracking, multi-flight storage or production activation. No main merge.

## Next
Add standalone numerical tests, integrate helper with staged owner bounds, derive pass-wide conservative legacy clip plane guard including matrix composition errors and reject unsafe cases. Validate native parity before allowing certified dispatch. Add dirty tracking, bounded multi-flight storage, measured routing and skills updates.
