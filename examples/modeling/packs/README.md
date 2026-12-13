# Modeling asset pack examples

`tavern-props.pack.json` packs four models of `../scripts/` (crate, barrel, chair, lamp). Create the models in a
project (`modeling_script {name, source}` with each script), copy this file to `<project>/models/packs/`, then call
`modeling_pack_export {id:"tavern-props"}`. See `docs/modeling-packages.md`; `tests/modeling/asset_pack.cpp` builds
the same pack.
