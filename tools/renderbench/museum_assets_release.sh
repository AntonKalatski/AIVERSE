#!/bin/bash
# Upload the museum's licensed third-party build inputs to the PRIVATE draft release that
# .github/workflows/museum-windows.yml reads (never committed; the draft is never published).
#   tools/renderbench/museum_assets_release.sh [metahumans-dir] [weapons-dir]
# defaults: $BUILD_VOLUME/AIVERSE-builds/material-showcase/metahumans (decoded by museum_metahumans.py)
#           demos/museum/assets-incoming (fps_pistol_animations.glb, t77_handgun.glb, akm.glb)
# Needs gh logged in with write access to the repository. Safe to re-run: assets are replaced.
# Licences (owner decision 2026-11-30): MetaHuman (c) Epic Games, Inc.; Sketchfab weapons CC BY 4.0.
set -euo pipefail
SRC="$(cd "$(dirname "$0")/../.." && pwd)"
REPO="${AIVERSE_ASSETS_REPO:-chromealex/AIVERSE}"
TAG="${AIVERSE_ASSETS_TAG:-museum-assets-2026-11-30}"
. "$SRC/tools/env/build_volume.sh"
MH="${1:-$(aiverse_build_volume || echo /nonexistent-build-volume)/AIVERSE-builds/material-showcase/metahumans}"
WP="${2:-$SRC/demos/museum/assets-incoming}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/museum-assets.XXXXXX")"
FILES=()
sum() { if command -v sha256sum >/dev/null; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }

if [ -d "$MH" ]; then
  ( cd "$MH" && L=(); for n in ada bo bruce taro; do
      [ -f "$n/model.glb" ] || { echo "missing $MH/$n/model.glb" >&2; exit 1; }
      L+=("$n/model.glb"); [ -f "$n/mh_materials.json" ] && L+=("$n/mh_materials.json"); done
    zip -q -X "$WORK/museum-metahumans.zip" "${L[@]}" && sum "${L[@]}" > "$WORK/museum-metahumans.contents.sha256" )
  FILES+=(museum-metahumans.zip museum-metahumans.contents.sha256)
else
  echo "no MetaHuman folder $MH: not uploaded"
fi
W=(); for f in fps_pistol_animations.glb t77_handgun.glb akm.glb; do [ -f "$WP/$f" ] && W+=("$f"); done
if [ ${#W[@]} -gt 0 ]; then
  ( cd "$WP" && zip -q -X "$WORK/museum-weapons.zip" "${W[@]}" && sum "${W[@]}" > "$WORK/museum-weapons.contents.sha256" )
  FILES+=(museum-weapons.zip museum-weapons.contents.sha256)
  echo "weapons: ${W[*]}"
else
  echo "no weapon GLBs in $WP: museum-weapons.zip not uploaded"
fi
[ ${#FILES[@]} -gt 0 ] || { echo "nothing to upload"; exit 1; }
( cd "$WORK" && sum "${FILES[@]}" > SHA256SUMS && cat SHA256SUMS )
FILES+=(SHA256SUMS)

ID="$(gh api "repos/$REPO/releases?per_page=100" --jq ".[] | select(.tag_name==\"$TAG\") | .id" | head -1)"
if [ -z "$ID" ]; then
  ID="$(gh api --method POST "repos/$REPO/releases" -f tag_name="$TAG" -f target_commitish=main \
        -f name="museum-assets (private build inputs)" -F draft=true \
        -f body="Private build inputs for .github/workflows/museum-windows.yml (draft: never publish). MetaHuman (c) Epic Games, Inc.; Sketchfab weapons CC BY 4.0; see tools/renderbench/museum_assets.py." --jq .id)"
  echo "created draft release $ID"
fi
for f in "${FILES[@]}"; do   # replace an existing asset of the same name
  OLD="$(gh api "repos/$REPO/releases/$ID/assets?per_page=100" --jq ".[] | select(.name==\"$f\") | .id")"
  [ -n "$OLD" ] && gh api --method DELETE "repos/$REPO/releases/assets/$OLD"
  gh api --method POST "https://uploads.github.com/repos/$REPO/releases/$ID/assets?name=$f" \
    -H "Content-Type: application/octet-stream" --input "$WORK/$f" --jq '"uploaded \(.name) \(.size) bytes"'
done
rm -rf "$WORK"
