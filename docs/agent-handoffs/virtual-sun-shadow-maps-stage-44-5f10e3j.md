# Stage 44.5f10e3j — Legacy mesh outline compatibility

Base 1e220cf54cfec833c234472123f76a7974adfda0.
Remove selection/hover blanket exclusion for legacy per-model inflated-hull outline; renderer phase 3 uses ordinary PSO, not shadow raster or VSM receiver. Check finite nonnegative outline on actual actor packet. Keep editor screen-space selection-mask gate.

Native compile, CTest, GPU parity, timing and skill catalog NOT RUN. Main unchanged. Combined batch e3i/e3j/e3k.
