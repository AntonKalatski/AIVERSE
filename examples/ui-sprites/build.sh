#!/usr/bin/env bash
# Build the standalone generator outside the checkout with the active Emscripten SDK.
set -euo pipefail
cd "$(dirname "$0")/../.."
out="${1:?Pass an external output directory}"
mkdir -p "$out"
for source in tools/art2d/EmbedArt.cmake tools/art2d/*.png; do
    if [[ ! -s "$out/UiArtData.cpp" || "$source" -nt "$out/UiArtData.cpp" ]]; then
        cmake "-DOUT=$out/UiArtData.tmp" -P tools/art2d/EmbedArt.cmake
        mv "$out/UiArtData.tmp" "$out/UiArtData.cpp"
        break
    fi
done
em++ -fexceptions -std=c++20 -O3 -flto -DNDEBUG -ffile-prefix-map="$PWD"=. \
    -I. -Ilibraries/include -Ithird_party/stb_image_write -Ithird_party/stb \
    examples/ui-sprites/generator.cpp tools/art2d/UiSprites.cpp tools/art2d/UiControls.cpp tools/art2d/UiPaint.cpp tools/branding/BrandImage.cpp \
    "$out/UiArtData.cpp" engine/atlas/ImageDecode.cpp \
    engine/splash/SplashData.cpp engine/core/Fixed.cpp engine/data/Json.cpp \
    --no-entry -sENVIRONMENT=web -sFILESYSTEM=0 -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=33554432 \
    -sEXPORTED_RUNTIME_METHODS=ccall,UTF8ToString -sSINGLE_FILE=1 \
    -o "$out/baker.js"
python3 - "$out" <<'PY'
from pathlib import Path
import sys
out = Path(sys.argv[1])
template = Path('examples/ui-sprites/generator.html').read_text()
script = (out/'baker.js').read_text().replace('</script>', r'<\/script>')
(out/'generator.html').write_text(template.replace('src="baker.js">', '>'+script))
PY
