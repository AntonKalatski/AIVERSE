#!/usr/bin/env python3
"""MIMIC (video mocap) reference sidecar: MediaPipe Pose Landmarker over a video file → AIVERSE keypoint file.

Runs outside the engine (Python, MediaPipe Tasks, OpenCV) and writes the raw-set format that
engine/animation/capture/LandmarkJson.h imports (parseLandmarkJson, `mocap_import` in Studio / MCP):

    {"format": "landmarks", "set": "blazepose33", "space": "world" | "image", "fps": 30,
     "image": [w, h], "frames": [{"t": 0.0, "points": [[x, y, z, c], ...]}]}

World space (default) uses MediaPipe's metric, hip-centred world landmarks (feed processFeet with the hip-centred
contact detection, which rebuilds the root path); image space uses pixel landmarks for liftTrack. Frames without a
person carry an empty point list. The model file (pose_landmarker_full.task / _heavy / _lite) is the user's own copy
from the MediaPipe model page; nothing is downloaded by this script.

    pip install mediapipe opencv-python-headless
    python3 tools/mocap/mediapipe_landmarks.py --model pose_landmarker_full.task --video clip.mp4 --out clip.landmarks.json
    python3 tools/mocap/mediapipe_landmarks.py --self-test out.json     # format check without MediaPipe
"""
import argparse
import json
import sys


def frame_record(t, landmarks, image_size=None, world=True):
    """One output frame from MediaPipe landmarks (objects with x, y, z, visibility) or None (no person)."""
    if landmarks is None:
        return {"t": round(t, 6), "points": []}
    pts = []
    for lm in landmarks:
        vis = getattr(lm, "visibility", None)
        pres = getattr(lm, "presence", None)
        c = vis if vis is not None else (pres if pres is not None else 1.0)
        if world:
            pts.append([round(lm.x, 5), round(lm.y, 5), round(lm.z, 5), round(float(c), 4)])
        else:
            w, h = image_size
            pts.append([round(lm.x * w, 3), round(lm.y * h, 3), round(lm.z * w, 3), round(float(c), 4)])
    return {"t": round(t, 6), "points": pts}


def document(frames, fps, image_size, world):
    return {"format": "landmarks", "set": "blazepose33", "space": "world" if world else "image", "fps": fps,
            "image": list(image_size), "source": "mediapipe-pose-landmarker", "frames": frames}


def run(args):
    try:
        import cv2
        import mediapipe as mp
        from mediapipe.tasks.python import BaseOptions, vision
    except ImportError as e:
        print(f"mediapipe_landmarks: {e}. Install: pip install mediapipe opencv-python-headless", file=sys.stderr)
        return 2
    cap = cv2.VideoCapture(args.video)
    if not cap.isOpened():
        print("mediapipe_landmarks: cannot open the video", file=sys.stderr)
        return 1
    fps = cap.get(cv2.CAP_PROP_FPS) or 30.0
    w = int(cap.get(cv2.CAP_PROP_FRAME_WIDTH))
    h = int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT))
    opts = vision.PoseLandmarkerOptions(base_options=BaseOptions(model_asset_path=args.model),
                                        running_mode=vision.RunningMode.VIDEO, num_poses=1,
                                        min_pose_detection_confidence=args.min_confidence,
                                        min_pose_presence_confidence=args.min_confidence,
                                        min_tracking_confidence=args.min_confidence)
    frames, index, found = [], 0, 0
    with vision.PoseLandmarker.create_from_options(opts) as lm:
        while True:
            ok, bgr = cap.read()
            if not ok:
                break
            if args.max_frames and index >= args.max_frames:
                break
            t = index / fps
            image = mp.Image(image_format=mp.ImageFormat.SRGB, data=cv2.cvtColor(bgr, cv2.COLOR_BGR2RGB))
            res = lm.detect_for_video(image, int(round(t * 1000)))
            people = res.pose_world_landmarks if not args.image else res.pose_landmarks
            person = people[0] if people else None
            found += person is not None
            frames.append(frame_record(t, person, (w, h), world=not args.image))
            index += 1
    cap.release()
    with open(args.out, "w", encoding="utf-8") as f:
        json.dump(document(frames, fps, (w, h), not args.image), f, separators=(",", ":"))
    print(f"mediapipe_landmarks: {index} frames, person in {found}, {'image' if args.image else 'world'} space")
    return 0 if index else 1


def self_test(out):
    class P:
        def __init__(self, x, y, z, v):
            self.x, self.y, self.z, self.visibility = x, y, z, v
    person = [P(0.01 * i, -0.02 * i, 0.003 * i, 0.9) for i in range(33)]
    frames = [frame_record(0.0, person), frame_record(1 / 30, None), frame_record(2 / 30, person)]
    with open(out, "w", encoding="utf-8") as f:
        json.dump(document(frames, 30.0, (640, 480), True), f)
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--model", help="pose_landmarker_*.task")
    ap.add_argument("--video")
    ap.add_argument("--out")
    ap.add_argument("--image", action="store_true", help="pixel landmarks (for lifting) instead of world landmarks")
    ap.add_argument("--min-confidence", type=float, default=0.5)
    ap.add_argument("--max-frames", type=int, default=0)
    ap.add_argument("--self-test", metavar="OUT")
    a = ap.parse_args()
    if a.self_test:
        return self_test(a.self_test)
    if not (a.model and a.video and a.out):
        ap.error("--model, --video and --out are required")
    return run(a)


if __name__ == "__main__":
    sys.exit(main())
