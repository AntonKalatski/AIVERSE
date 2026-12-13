# Stage 44.5f10e5h — Conservative measured-cost recommendation

Base: 5f0aa794b87dad6832779a85a6edb88f367dc7ca. Branch feature/virtual-sun-shadow-maps.

New standalone header-only cost window and recommendation policy; independently certified workload identity, eight valid samples per pure mode, median CPU/GPU times, coarse triangle reduction, 10% bottleneck proxy gain with <=5% component regression, three independent confirming windows and two-window hold. Reject invalid/mixed/uncertified/dirty samples; no actual auto host selection. CPU test added to gpu_timing_router_test.cpp. Updated STRATA contract, skill, VSM manifest and roadmap including previous timing stage. Retained metadata records are not VRAM; GPU/CPU max is a proxy, not end-to-end measured latency.

Verification: source diff and JSON reviewed; compilation and tests NOT RUN at commit. No native measurements or production activation. Main unchanged. Next: native compile/repair, attach complete immutable timing context and actual owned GPU memory estimates, collect clean matched A/B windows and independently approve quality before consuming recommendations. Never infer workload identity from camera ID alone.
