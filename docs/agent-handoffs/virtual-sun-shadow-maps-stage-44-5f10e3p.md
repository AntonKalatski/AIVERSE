# Stage 44.5f10e3p — Renderer read-only secondary receiver path

Base 9bcbc2ed82fc45f95baa7a32194cfb202eb0c87f.
Add explicit publishSunVsmForViews and requestBorrowedSunVsmLighting. No secondary caster collection or page writes; pack primary projection/window/binding and keep conventional per-camera fallback for unavailable pages and unsupported receiver variants. Verify actual sun direction and scope at use. Local pages not borrowed; no independent secondary feedback yet.

Native compile, CTest, GPU parity, timing and skill catalog NOT RUN. Main unchanged. Combined batch e3o/e3p/e3q.
