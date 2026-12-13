# Stage 44.5f10e2g — Studio rigid imported sources

2026-12-07. Base 76b9237b45ad4df1db7f74daff1b26ecadaecda3.

Extend the existing clean finite Studio preview route to bounded resident imported rigid opaque PBR models. The shared preview bounds helper accepts the actual world transform; preflight unions the existing document proxy model and every imported instance (max 4096). Material/team/graph overrides refuse, as do the existing alternate domains, pending loads, drag, hidden objects and FX. Actual draw rechecks material and rigid proof; accepted instances use the existing VSM-only static flag. No separate renderer or general animated Studio admission. Existing proxy builder excludes imported IDs. No default activation. Native compilation, Studio capture, CTest, GPU parity, performance and skill catalog NOT RUN. Main unchanged. Next: native fixture and baked+morph owner support.
