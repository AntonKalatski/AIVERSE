# Video mocap (MIMIC): animation from ordinary video

MIMIC turns ordinary footage (a phone video, a webcam, a recording) into skeleton animation for any humanoid model.
You don't need a suit or markers. It ships in release 4.2.0: the CMake flag `AIVERSE_VIDEO_MOCAP` is ON by default
once the engine version is 4.2.0. In earlier builds, configure with `-DAIVERSE_VIDEO_MOCAP=ON` to get the operations
and the Studio panel.

## Pipeline

1. **Keypoints.** There are two ways to get them:
   - Estimate them inside the engine from a project video. The in-engine estimator `neural` runs the project's own
     ONNX pose model through SYNAPSE. Layout presets: `rtmpose-coco17`, `rtmpose-halpe26`, `rtmw-wholebody133`
     (face and hands too) and `vitpose-coco17`.
   - Import a keypoint file. Supported files are MediaPipe output, the raw-set files written by
     `tools/mocap/mediapipe_landmarks.py`, OpenPose JSON and the native `aiverse.landmarks` format.

   Nothing is downloaded: the model and the video are files in your project.
2. **Clean up.** This step removes outliers, fills short gaps and smooths the track. Offline smoothing uses LOESS;
   live smoothing uses a One Euro filter. Bone lengths are made constant.
3. **Lift to 3D** (2D tracks only). Each frame is lifted along perspective rays using the subject's height and the
   camera's field of view or focal length.
4. **Feet.** The ground plane is found, then foot contacts are detected and feet are locked while planted (knee IK).
   For hip-centred data (MediaPipe world landmarks), the root path is rebuilt from the steps.
5. **Solve.** The track becomes rotations on any humanoid rig. Roles are suggested from bone names, or you give
   them. The clip is written into the authoring model as an undoable edit and can join a Motion Director sequence as a
   reference clip. Face blendshapes (52 channels) and 21-point hands drive VIVID faces and finger chains.

Every heavy step has a GPU twin (Vulkan, GLES and Metal) that is checked against the CPU code within a stated
tolerance. Details are in [docs/agents/motionweave.md](agents/motionweave.md), section "Video mocap (MIMIC)".

## In Studio

Open the **Video mocap** panel from the animation windows. The panel lets you:

- Pick a capture.
- Import a keypoint file, or estimate keypoints from a video with a pose model.
- Check the skeleton over the video picture. Colour shows confidence: green is sure, amber is doubtful, red is weak.
- Read the per-joint coverage.
- Follow the timeline lanes: planted feet, frames without a person, frames with few joints.
- Run **Clean up**, then **Put on a model**, starting with a dry run. Roles the capture can't drive are listed.
- Preview a **Webcam** through the same pose model and record a take as a new capture.

## From an agent or MCP

| Operation | What it does |
|---|---|
| `mocap_estimators` | Backends, model layout presets, keypoint sets |
| `mocap_import` | Keypoint file (`file`) or inline document (`document`), optional face file |
| `mocap_estimate` | Project video and `estimator: "neural"` with `options.model` and `options.preset`; range and stride |
| `mocap_get` | Summary, frames for overlays (at most 600 per call), `contacts: true` for planted-foot flags |
| `mocap_process` | Clean, lift, feet, with a report for each step |
| `mocap_solve` | Onto a model (`expectedModelRevision`, `dryRun`), optional `sequence` |
| `mocap_frame` | A video picture as PNG (display orientation) |
| `mocap_estimate_picture` | One PNG or JPEG picture (webcam preview); writes nothing |
| `mocap_record_camera` | Records a capture live from a camera (`device` from `camera_list`, or `file:<video>` to replay a clip as a camera) for `seconds` |

Captures are stored as `mocap/<name>.landmarks.json` and `mocap/<name>.face.json` in the project.

Typical session:

```
mocap_import   {"name": "walk", "file": "capture/walk.json"}
mocap_process  {"name": "walk"}
mocap_solve    {"name": "walk", "model": "hero", "dryRun": true}
mocap_solve    {"name": "walk", "model": "hero", "expectedModelRevision": 4, "sequence": "scene", "expectedSequenceRevision": 2}
```

## Live camera in a game

`engine/animation/capture/LiveCapture.h` turns a REEL camera into live keypoints. Ask for camera permission first
(`engine/platform/CameraPermission.h`, `"camera": true` in game.json), then each tick:

```cpp
video::CameraCapture cam;                       // cam.open({.device = "", .width = 1280, .height = 720}, &err)
capture::LiveMocap live(*estimator);            // estimator from createPoseEstimator("neural", {...})
if (capture::pumpCamera(cam, live) && live.hasPerson())
    drive(live.current());                      // image-space joints, One Euro smoothed, never blocks
```

`live.startRecording()` / `live.stopRecording()` give an image-space track with the unsmoothed estimates; process and
solve it like any other capture. Camera pictures are presentation-side input and never enter the deterministic
simulation directly.

## MediaPipe sidecar

```
pip install mediapipe
python3 tools/mocap/mediapipe_landmarks.py --model pose_landmarker_full.task --video take.mp4 --out capture/take.json
python3 tools/mocap/mediapipe_landmarks.py ... --image    # pixel landmarks, to be lifted by mocap_process
```

The `.task` model comes from Google's MediaPipe model page.

## Good footage

- One person, the whole body in frame, a camera that doesn't move.
- Side or three-quarter views give the best depth. Facing the camera works, but the step length is less certain.
- Upper-body footage drives the arms and head without root motion. A head-and-shoulders shot has nothing to drive
  the body, so `mocap_solve` refuses it with that reason.

## Limits

- Only Apache-2.0-class models are supported (RTMPose / RTMW, MediaPipe). SMPL-based models are not.
- The in-engine estimator follows one person. It has no person detector; the crop follows the previous frame.
- The webcam preview runs at a few pictures per second through the operation bridge. It is for checking poses and
  recording short takes.
