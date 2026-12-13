# MACRO comparison capture

This offline macOS tool samples the 16 native Texture Graph templates and
renders 17 shots (wood appears as a board and a tabletop). The left view
shows the base mesh. The centre includes showcase-specific procedural detail.
The right view shows the 256 × 256 material inputs. This is a standalone
Metal illustration, not a capture of the live museum or a runtime benchmark.

With the x86_64 macOS 15.6 build of aiverse_models, aiverse_macro and
aiverse_engine, Xcode, Python 3.10+, curl and FFmpeg with VideoToolbox, run

    python3 tools/macro/showcase/capture.py $BUILD_VOLUME/AIVERSE-builds/<worktree>/all-tests --frames 1

Omit the frame option for 120 frames per shot at 24 fps. The output is
showcase/comparison-120.mp4 under the build directory. Use a dedicated
showcase directory. Repeated runs replace its generated files.

The first run downloads 33 [CC0 Poly Haven](https://polyhaven.com/license)
source maps listed with their SHA-256 checksums in sources.json. Downloads
stay in the local build cache. Only downsampled 256 × 256 RGB data enters
the preview. The source photos supplied as visual references are not bundled.
