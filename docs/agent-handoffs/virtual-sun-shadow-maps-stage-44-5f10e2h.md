# Stage 44.5f10e2h — baked plus morph owner bounds

2026-12-07. Base ee978edc86b4314c026958d41e6c36f6c7da1c78.

Retain two double scalars per baked row (maximum absolute linear row sum and base dot magnitude). Existing endpoint hull plus a conservative signed morph displacement bound covers pre-skin morph and convex baked/palette blending. Reject nonfinite or excessive intermediate magnitudes; add rounding slack. No extra GPU resources or retained joint atlas. Actor admission reuses actual current weights and existing baked row resolver. Existing packet records row pair, blend and morph values. Bounds may be looser than per-joint exact intervals; measure page pressure before production. CPU fixture extends baked actor with signed and >1 morph weights and nonfinite refusal. Native build, CTest, Metal/Vulkan, performance and skill catalog NOT RUN. Main unchanged. Next: GPU owner parity and remaining FX/NEREID sources.
