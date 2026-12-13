# VSM for MACRO receivers — 8ac19b7 (with 4c557fd revert of f94f3fe)

Camera 3, same environment/flags as the parent folder. V0 = scene as is; V1 = `look.sunVsmMode: "auto"`;
V2 = `"split"`. All six runs exit 0, no warnings. `macroShadowActiveRadius` 3 (soil-daylight) / 0.6 (v-r06),
`shadowWorldTexelMetres` 0.00282 / 0.00123 in every variant.

`sunVsm` (V1; V2 identical except `mode: "split"`, `requestedSplit: true`):
`{"mode":"auto","pageJobs":32,"requestedSplit":false,"sourceInstances":0,"submitted":false,"admitted":false,"reason":"uncertified_source_or_profile"}`
No `sourceRefusal` key: the scene has `luma`, so the Luma route is taken and `sunVsmSourceEligible`'s
result is not reported. V1/V2 captures are byte-identical to V0, and V0 is byte-identical to the
b7c76fe baseline: VSM never engages, so artefacts, blade polygon and background shadowing are unchanged.

Why (temporary diagnostic print, not committed):
- Luma route (`lumaVsmReady`): `luma.localShadows.certified`=0, `localShadowRequested()`=0,
  moving lights present, scene has `models`, scene has `terra`.
- `sunVsmSourceEligible` refusal `scene`; true conditions: `streaming.enabled`, and the scene has
  `streaming`, `vivid`, `virtualTextures`, `walk`, `planarMirrors`, `reflectionProbes`, `nereidWater`;
  `lodExhibit.enabled`; `geometryScene` present but not loaded (`config.has("geometryScene")!=hasGeometryScene`).
  Profile stage would also refuse: `dynamicGi.enabled`, water surfaces configured.
