# Copyright 2026 Nathan Crews
# Original Author: Nathan Crews
# SPDX-License-Identifier: Apache-2.0
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Optional CV pose-estimation helper for sketch2pose.

Uses MediaPipe Pose if installed to extract 2D/3D landmarks and suggest initial
Genesis 9 bone rotations. Gracefully falls back to image-metadata + vision-first
guidance when MediaPipe is absent or when loose/cropped sketches have low CV confidence.
"""

from __future__ import annotations

import math
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

from PIL import Image


def _angle_2d(a: Tuple[float, float], b: Tuple[float, float]) -> float:
    """Return angle in degrees of vector a->b in image coordinates (+x right, +y down)."""
    return math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))


def _landmarks_to_g9_hints(lm: Any) -> Dict[str, Dict[str, float]]:
    """Convert MediaPipe 33-landmark pose into rough Genesis 9 upper/lower body hints."""
    # Indices: 11=l_shoulder, 12=r_shoulder, 13=l_elbow, 14=r_elbow, 15=l_wrist, 16=r_wrist
    # 23=l_hip, 24=r_hip, 25=l_knee, 26=r_knee, 27=l_ankle, 28=r_ankle
    hints: Dict[str, Dict[str, float]] = {}

    def pt(idx: int) -> Tuple[float, float, float]:
        p = lm[idx]
        return (p.x, p.y, getattr(p, "visibility", 0.0))

    ls, rs = pt(11), pt(12)
    le, re = pt(13), pt(14)
    lw, rw = pt(15), pt(16)

    # Approximate frontal-plane shoulder raise relative to A-pose (~45 deg down)
    if ls[2] > 0.35 and le[2] > 0.35:
        ang = _angle_2d((ls[0], ls[1]), (le[0], le[1]))
        # In image coords: +x is viewer-right (figure's left), +y is down.
        # A-pose left arm points ~+45 deg. Raising arm decreases angle toward 0 or negative.
        hints["lShoulder"] = {"x": 0.0, "y": 0.0, "z": round(45.0 - ang, 1)}

    if rs[2] > 0.35 and re[2] > 0.35:
        ang = _angle_2d((rs[0], rs[1]), (re[0], re[1]))
        # A-pose right arm points ~+135 deg. Raising arm increases toward 180 or -135.
        delta = ang - 135.0
        if delta > 180.0:
            delta -= 360.0
        hints["rShoulder"] = {"x": 0.0, "y": 0.0, "z": round(-delta, 1)}

    if ls[2] > 0.35 and le[2] > 0.35 and lw[2] > 0.35:
        v1 = (le[0] - ls[0], le[1] - ls[1])
        v2 = (lw[0] - le[0], lw[1] - le[1])
        dot = v1[0] * v2[0] + v1[1] * v2[1]
        n1 = math.hypot(*v1)
        n2 = math.hypot(*v2)
        if n1 > 1e-4 and n2 > 1e-4:
            bend = math.degrees(math.acos(max(-1.0, min(1.0, dot / (n1 * n2)))))
            hints["lForearm"] = {"x": 0.0, "y": round(-bend, 1), "z": 0.0}

    if rs[2] > 0.35 and re[2] > 0.35 and rw[2] > 0.35:
        v1 = (re[0] - rs[0], re[1] - rs[1])
        v2 = (rw[0] - re[0], rw[1] - re[1])
        dot = v1[0] * v2[0] + v1[1] * v2[1]
        n1 = math.hypot(*v1)
        n2 = math.hypot(*v2)
        if n1 > 1e-4 and n2 > 1e-4:
            bend = math.degrees(math.acos(max(-1.0, min(1.0, dot / (n1 * n2)))))
            hints["rForearm"] = {"x": 0.0, "y": round(bend, 1), "z": 0.0}

    return hints


def estimate_pose_from_image(image_path: str) -> Dict[str, Any]:
    """Inspect a sketch image and return dimensions plus optional CV pose hints."""
    path = Path(image_path)
    if not path.exists():
        raise FileNotFoundError(f"Sketch image not found: {image_path}")

    with Image.open(path) as img:
        width, height = img.size
        mode = img.mode
        rgb = img.convert("RGB")

    result: Dict[str, Any] = {
        "image_path": str(path.resolve()),
        "width": width,
        "height": height,
        "mode": mode,
        "aspect_ratio": round(width / max(1, height), 3),
        "cv_backend": None,
        "landmarks_detected": False,
        "suggested_g9_rotations": {},
        "notes": [],
    }

    try:
        import mediapipe as mp  # type: ignore
        import numpy as np  # type: ignore
    except ImportError:
        result["notes"].append(
            "MediaPipe is not installed (optional [cv] extra). "
            "Use LLM visual inspection of the sketch + get_genesis9_rig_guide() to estimate bone rotations directly."
        )
        return result

    result["cv_backend"] = "mediapipe_pose"
    arr = np.array(rgb)
    with mp.solutions.pose.Pose(static_image_mode=True, model_complexity=1, min_detection_confidence=0.35) as pose:
        res = pose.process(arr)

    if not res.pose_landmarks:
        result["notes"].append(
            "MediaPipe did not detect confident landmarks (common for loose/stylized/cropped sketches). "
            "Use LLM visual inspection directly and refine via render_viewport_preview()."
        )
        return result

    lm = res.pose_landmarks.landmark
    key_indices = {
        "nose": 0,
        "left_shoulder": 11,
        "right_shoulder": 12,
        "left_elbow": 13,
        "right_elbow": 14,
        "left_wrist": 15,
        "right_wrist": 16,
        "left_hip": 23,
        "right_hip": 24,
        "left_knee": 25,
        "right_knee": 26,
    }
    landmarks_out: Dict[str, Dict[str, float]] = {}
    for label, idx in key_indices.items():
        p = lm[idx]
        landmarks_out[label] = {
            "x": round(float(p.x), 4),
            "y": round(float(p.y), 4),
            "z": round(float(p.z), 4),
            "visibility": round(float(getattr(p, "visibility", 0.0)), 3),
        }

    result["landmarks_detected"] = True
    result["landmarks"] = landmarks_out
    result["suggested_g9_rotations"] = _landmarks_to_g9_hints(lm)
    result["notes"].append(
        "CV hints are 2D-projected approximations; verify depth/twist visually and refine with render_viewport_preview()."
    )
    return result
