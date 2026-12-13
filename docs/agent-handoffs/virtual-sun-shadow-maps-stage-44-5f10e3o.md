# Stage 44.5f10e3o — Revocable same-fence page publication

Base 9bcbc2ed82fc45f95baa7a32194cfb202eb0c87f.
SunVsmCasterPages exposes a read-only publication for a valid complete primary binding. Metadata is retained across beginScene but revoked before any atlas write, suspend, or release, even if a consumer retained a strong reference. Exact device/fence, audience, world epoch and owner publication checks; no duplicate GPU allocation.

Native compile, CTest, GPU parity, timing and skill catalog NOT RUN. Main unchanged. Combined batch e3o/e3p/e3q.
