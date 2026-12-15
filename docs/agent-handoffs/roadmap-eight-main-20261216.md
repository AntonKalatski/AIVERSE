# Roadmap status audit · 2026-12-16

Source 05dc2199c4bd53f28ef9821587644e47bb9808c8. Reconciled the 24 current
items from the public roadmap with main 7801d63e4e. Only eight items move
to done. Dates are the dates of integration in Moscow. The release targets
and 16 other current cards are unchanged. Only docs/devlog/systems.json
and its generated docs/devlog/live/site.json are affected.

- PRISMA cloud transmission 0b1ac9cf56. The Metal route shows whole-frame
  GPU p95 of 48.32 ms before and 32.96 ms after. See
  docs/evidence/macro-sand-grass-20261202/shaft-performance.json.
- RmlUi lifetime e89f55488b, UTF-8 clipping 0d4bd2acf8 and wizard
  template explanation 32ab30ae91.
- Optional road and 2D views 327ec678e2, bcrypt d3ab997172, separate
  Hospital SDK 0.2.0 catalog integration ed84b73a46.
- WebGPU relative build directory ed59fa90d9. Both tools contain the fix.
  An independent smoke.mjs run remains unconfirmed. No platform readiness
  or feature-manifest statuses have changed.

Mac run-tests.sh --quick --no-build used the unchanged Debug build from
146d1db531 after checking all non-doc inputs. CTest took 1085.68 seconds.
Of 988 tests, 981 passed, none failed and seven were skipped
(museum_range_assets, video_clip_ops, material_technique_frame,
model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame,
lens_metal_frame). The concurrent 2fffdedc5d added only a 4.2 release
diary entry and generated feed. Regenerated the feed and verified the
eight changes against that base. Site check passed with 293 entries and
no errors. Next verify Site, Pages and the two public roadmap languages.
