# Video mocap (MIMIC) — RTMPose with real weights and Metal twins on the Mac

- Run by the Mac session (through the coordinator) on branch SHA `ada88dae`; reports committed in
  `docs/evidence/video-mocap-rtmpose-mac/` (written by `tools/mocap/rtmpose_footage_check.py`, no local paths).
- Models: OpenMMLab RTMPose-m SimCC body7, halpe26 (`rtmpose-halpe26`) and COCO 17 (`rtmpose-coco17`), 256x192.
- Footage: Mixkit 4855 (man side-on, 1080p, 356 frames) and 32743 (woman three-quarter, 720p, 386 frames).

## Results (in-engine `neural` estimator through SYNAPSE, CPU backend, vs MediaPipe image landmarks)

| Clip / model | Person found | Mean px | PCK@0.2 torso | Foot contact segments after mocap_process |
|---|---|---|---|---|
| man / halpe26 | 356/356 | 11.8 | 0.9894 | 5 |
| man / coco17 | 356/356 | 11.35 | 0.991 | 1 (COCO 17 has no heel/toe) |
| woman / halpe26 | 386/386 | 7.71 | 0.9987 | 9 |
| woman / coco17 | 386/386 | 6.8 | 0.9992 | 14 |

No unsupported ONNX operators. `aiverse_video_mocap_gpu_metal`: "VIDEO MOCAP GPU twins PASS" (Metal gate for C6/C7).

## Findings

- About 4 s per picture on the CPU backend: fine offline, far too slow for a live webcam. The editor ops run
  headless without a compute device, so `backend: gpu` cannot be used there yet; live use needs the GPU session
  (SYNAPSE `Backend::Gpu` with a host device) or a faster CPU path.

## Still open

Real webcam through `mocap_record_camera` (Mac session with the user).
