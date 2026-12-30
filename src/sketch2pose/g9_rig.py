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

"""Genesis 9 (G9) skeleton definitions, axis conventions, anatomical limits, and hand presets.

In DAZ Studio, Genesis 9 uses lowercase underscore-separated bone names:
    Spine: hip, pelvis, spine1, spine2, spine3, spine4, neck1, neck2, head
    Arms:  l_shoulder (collar), l_upperarm, l_forearm, l_hand (+ r_*)
    Legs:  l_thigh, l_shin, l_foot, l_toes (+ r_*)
    Hands: l_thumb1..3, l_index1..3, l_mid1..3, l_ring1..3, l_pinky1..3 (+ r_*)

Each bone exposes local Euler rotation controls: XRotate, YRotate, ZRotate (degrees).
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Dict, Iterable, List, Optional, Tuple


@dataclass(frozen=True)
class BoneSpec:
    """Specification for a single Genesis 9 bone."""

    name: str
    parent: Optional[str]
    group: str
    x_limits: Tuple[float, float]
    y_limits: Tuple[float, float]
    z_limits: Tuple[float, float]
    axis_notes: str


# Alias map from Genesis 8 / camelCase names to canonical Genesis 9 bone names.
G8_TO_G9_ALIASES: Dict[str, str] = {
    "abdomenLower": "spine1",
    "abdomenUpper": "spine2",
    "chestLower": "spine3",
    "chestUpper": "spine4",
    "neckLower": "neck1",
    "neckUpper": "neck2",
    "lCollar": "l_shoulder",
    "lShoulder": "l_upperarm",
    "lForearm": "l_forearm",
    "lHand": "l_hand",
    "rCollar": "r_shoulder",
    "rShoulder": "r_upperarm",
    "rForearm": "r_forearm",
    "rHand": "r_hand",
    "lThigh": "l_thigh",
    "lShin": "l_shin",
    "lFoot": "l_foot",
    "lToe": "l_toes",
    "rThigh": "r_thigh",
    "rShin": "r_shin",
    "rFoot": "r_foot",
    "rToe": "r_toes",
}


G9_BONES: Dict[str, BoneSpec] = {
    "hip": BoneSpec(
        "hip", None, "root",
        (-180.0, 180.0), (-180.0, 180.0), (-180.0, 180.0),
        "Root pelvis/hip: +X tilts forward, +Y turns toward figure's left, +Z side-tilts left.",
    ),
    "pelvis": BoneSpec(
        "pelvis", "hip", "spine",
        (-25.0, 25.0), (-15.0, 15.0), (-10.0, 10.0),
        "Lower pelvis counter-tilt: +X tilts forward, +Y twists left, +Z side-bends left.",
    ),
    "spine1": BoneSpec(
        "spine1", "hip", "spine",
        (-20.0, 35.0), (-15.0, 15.0), (-15.0, 15.0),
        "Lower abdomen: +X bends/slouches forward, -X lifts chest/arches back, +Y twists left, +Z side-bends left.",
    ),
    "spine2": BoneSpec(
        "spine2", "spine1", "spine",
        (-25.0, 40.0), (-20.0, 20.0), (-24.0, 24.0),
        "Upper abdomen: +X bends forward, -X arches back, +Y twists left, +Z side-bends left.",
    ),
    "spine3": BoneSpec(
        "spine3", "spine2", "spine",
        (-25.0, 35.0), (-12.0, 12.0), (-20.0, 20.0),
        "Lower chest: +X bends forward, -X arches back, +Y twists left, +Z side-bends left.",
    ),
    "spine4": BoneSpec(
        "spine4", "spine3", "spine",
        (-15.0, 15.0), (-10.0, 10.0), (-10.0, 10.0),
        "Upper ribcage: +X bends forward, -X lifts chest/arches back, +Y twists left, +Z side-bends left.",
    ),
    "neck1": BoneSpec(
        "neck1", "spine4", "head_neck",
        (-25.0, 40.0), (-22.0, 22.0), (-40.0, 40.0),
        "+X tilts chin down, -X tilts head back/up, +Y turns head toward figure's left (-Y toward figure's right / viewer's left), +Z tilts ear to left shoulder.",
    ),
    "neck2": BoneSpec(
        "neck2", "neck1", "head_neck",
        (-27.0, 24.0), (-22.0, 22.0), (-10.0, 10.0),
        "+X nods down, -X tilts up, +Y turns toward figure's left (-Y toward figure's right), +Z tilts left.",
    ),
    "head": BoneSpec(
        "head", "neck2", "head_neck",
        (-30.0, 25.0), (-22.0, 22.0), (-20.0, 20.0),
        "+X nods chin down, -X looks up, +Y turns head toward figure's left (-Y toward figure's right), +Z tilts head left. Max neck1+neck2+head Y turn is +/-66 deg.",
    ),
    # Left arm (Genesis 9 A-pose: arms angled ~48 deg down from horizontal)
    "l_shoulder": BoneSpec(
        "l_shoulder", "spine4", "left_arm",
        (-30.0, 30.0), (-26.0, 17.0), (-10.0, 55.0),
        "Left collar/clavicle: +Z shrugs left shoulder up (required for overhead reach), -Z drops shoulder; -Y swings clavicle forward, +Y pulls back.",
    ),
    "l_upperarm": BoneSpec(
        "l_upperarm", "l_shoulder", "left_arm",
        (-95.0, 80.0), (-110.0, 40.0), (-40.0, 90.0),
        "+Z raises left arm up toward head, -Z lowers arm to side; -Y swings left arm FORWARD across chest, +Y pulls arm backward; +X/-X twists.",
    ),
    "l_forearm": BoneSpec(
        "l_forearm", "l_upperarm", "left_arm",
        (-90.0, 80.0), (-135.0, 20.0), (0.0, 0.0),
        "-Y bends left elbow (flexes forearm toward bicep); +X/-X pronates/supinates forearm and palm (Z is locked 0).",
    ),
    "l_hand": BoneSpec(
        "l_hand", "l_forearm", "left_arm",
        (-10.0, 10.0), (-28.0, 30.0), (-70.0, 80.0),
        "Left wrist: Z bends palm up/down, Y deviates side-to-side (use l_forearm.x for palm twist).",
    ),
    # Right arm
    "r_shoulder": BoneSpec(
        "r_shoulder", "spine4", "right_arm",
        (-30.0, 30.0), (-17.0, 26.0), (-55.0, 10.0),
        "Right collar/clavicle: -Z shrugs right shoulder up (required for overhead reach), +Z drops shoulder; +Y swings clavicle forward, -Y pulls back.",
    ),
    "r_upperarm": BoneSpec(
        "r_upperarm", "r_shoulder", "right_arm",
        (-95.0, 80.0), (-40.0, 110.0), (-90.0, 40.0),
        "-Z raises right arm up toward head, +Z lowers arm to side; +Y swings right arm FORWARD across chest, -Y pulls arm backward; +X/-X twists.",
    ),
    "r_forearm": BoneSpec(
        "r_forearm", "r_upperarm", "right_arm",
        (-90.0, 80.0), (-20.0, 135.0), (0.0, 0.0),
        "+Y bends right elbow (flexes forearm toward bicep); +X/-X pronates/supinates forearm and palm (Z is locked 0).",
    ),
    "r_hand": BoneSpec(
        "r_hand", "r_forearm", "right_arm",
        (-10.0, 10.0), (-30.0, 28.0), (-80.0, 70.0),
        "Right wrist: Z bends palm up/down, Y deviates side-to-side (use r_forearm.x for palm twist).",
    ),
    # Left leg
    "l_thigh": BoneSpec(
        "l_thigh", "pelvis", "left_leg",
        (-115.0, 35.0), (-75.0, 75.0), (-24.0, 90.0),
        "-X swings left leg forward/up, +X extends leg back; +Z abducts leg outward; +Y twists.",
    ),
    "l_shin": BoneSpec(
        "l_shin", "l_thigh", "left_leg",
        (-12.0, 155.0), (-25.0, 10.0), (-5.0, 5.0),
        "+X bends left knee backward.",
    ),
    "l_foot": BoneSpec(
        "l_foot", "l_shin", "left_leg",
        (-45.0, 65.0), (-25.0, 10.0), (-45.0, 30.0),
        "+X points toes down (plantarflex), -X pulls toes up (dorsiflex).",
    ),
    "l_toes": BoneSpec(
        "l_toes", "l_foot", "left_leg",
        (-65.0, 55.0), (-15.0, 15.0), (-15.0, 15.0),
        "+X curls toes down, -X bends toes up.",
    ),
    # Right leg
    "r_thigh": BoneSpec(
        "r_thigh", "pelvis", "right_leg",
        (-115.0, 35.0), (-75.0, 75.0), (-90.0, 24.0),
        "-X swings right leg forward/up, +X extends leg back; -Z abducts leg outward; -Y twists.",
    ),
    "r_shin": BoneSpec(
        "r_shin", "r_thigh", "right_leg",
        (-12.0, 155.0), (-10.0, 25.0), (-5.0, 5.0),
        "+X bends right knee backward.",
    ),
    "r_foot": BoneSpec(
        "r_foot", "r_shin", "right_leg",
        (-45.0, 65.0), (-10.0, 25.0), (-30.0, 45.0),
        "+X points toes down (plantarflex), -X pulls toes up (dorsiflex).",
    ),
    "r_toes": BoneSpec(
        "r_toes", "r_foot", "right_leg",
        (-65.0, 55.0), (-15.0, 15.0), (-15.0, 15.0),
        "+X curls toes down, -X bends toes up.",
    ),
}

# Add Genesis 9 finger bones for both hands using Genesis9.dsf curl/spread limits
_FINGERS = ("thumb", "index", "mid", "ring", "pinky")
for _side, _hand in (("l", "l_hand"), ("r", "r_hand")):
    for _finger in _FINGERS:
        _prev = _hand
        for _seg in (1, 2, 3):
            _bname = f"{_side}_{_finger}{_seg}"
            if _finger == "thumb":
                _ylims = (-30.0, 70.0) if _side == "l" else (-70.0, 30.0)
                _zlims = (0.0, 0.0) if _seg == 2 else (-45.0, 45.0)
                _curl_note = "+Y curls thumb" if _side == "l" else "-Y curls thumb"
            else:
                _ylims = (-30.0, 30.0)
                _zlims = (-105.0, 50.0) if _side == "l" else (-50.0, 105.0)
                _curl_note = "-Z curls into palm" if _side == "l" else "+Z curls into palm"
            G9_BONES[_bname] = BoneSpec(
                name=_bname,
                parent=_prev,
                group=f"{_side}_hand",
                x_limits=(-35.0, 35.0),
                y_limits=_ylims,
                z_limits=_zlims,
                axis_notes=f"{_side.upper()} {_finger} segment {_seg}: {_curl_note}, Y spreads.",
            )
            _prev = _bname


def _zero_hand_template() -> Dict[str, Dict[str, float]]:
    out: Dict[str, Dict[str, float]] = {}
    for finger in _FINGERS:
        for seg in (1, 2, 3):
            out[f"{finger}{seg}"] = {"x": 0.0, "y": 0.0, "z": 0.0}
    return out


# Canonical left-hand presets (Genesis9.dsf: left index..pinky curl on -Z, spread on Y; left thumb curls on +Y).
# expand_hand_preset('r', ...) negates Y and Z so right index..pinky curl on +Z and right thumb curls on -Y.
HAND_PRESETS: Dict[str, Dict[str, Dict[str, float]]] = {
    "neutral": _zero_hand_template(),
    "open_spread": {
        **_zero_hand_template(),
        "thumb1": {"x": 5.0, "y": -18.0, "z": 18.0},
        "thumb2": {"x": 0.0, "y": -8.0, "z": 0.0},
        "index1": {"x": 0.0, "y": -14.0, "z": 8.0},
        "index2": {"x": 0.0, "y": 0.0, "z": 4.0},
        "mid1": {"x": 0.0, "y": -3.0, "z": 8.0},
        "mid2": {"x": 0.0, "y": 0.0, "z": 4.0},
        "ring1": {"x": 0.0, "y": 8.0, "z": 8.0},
        "ring2": {"x": 0.0, "y": 0.0, "z": 4.0},
        "pinky1": {"x": 0.0, "y": 16.0, "z": 8.0},
        "pinky2": {"x": 0.0, "y": 0.0, "z": 4.0},
    },
    "relaxed": {
        **_zero_hand_template(),
        "thumb1": {"x": 4.0, "y": 10.0, "z": -8.0},
        "thumb2": {"x": 0.0, "y": 14.0, "z": 0.0},
        "thumb3": {"x": 0.0, "y": 10.0, "z": 0.0},
        "index1": {"x": 0.0, "y": -3.0, "z": -16.0},
        "index2": {"x": 0.0, "y": 0.0, "z": -22.0},
        "index3": {"x": 0.0, "y": 0.0, "z": -14.0},
        "mid1": {"x": 0.0, "y": 0.0, "z": -22.0},
        "mid2": {"x": 0.0, "y": 0.0, "z": -26.0},
        "mid3": {"x": 0.0, "y": 0.0, "z": -16.0},
        "ring1": {"x": 0.0, "y": 2.0, "z": -28.0},
        "ring2": {"x": 0.0, "y": 0.0, "z": -30.0},
        "ring3": {"x": 0.0, "y": 0.0, "z": -18.0},
        "pinky1": {"x": 0.0, "y": 4.0, "z": -32.0},
        "pinky2": {"x": 0.0, "y": 0.0, "z": -34.0},
        "pinky3": {"x": 0.0, "y": 0.0, "z": -20.0},
    },
    "fist": {
        **_zero_hand_template(),
        "thumb1": {"x": 10.0, "y": 28.0, "z": -18.0},
        "thumb2": {"x": 0.0, "y": 45.0, "z": 0.0},
        "thumb3": {"x": 0.0, "y": 35.0, "z": 0.0},
        "index1": {"x": 0.0, "y": 0.0, "z": -82.0},
        "index2": {"x": 0.0, "y": 0.0, "z": -90.0},
        "index3": {"x": 0.0, "y": 0.0, "z": -65.0},
        "mid1": {"x": 0.0, "y": 0.0, "z": -85.0},
        "mid2": {"x": 0.0, "y": 0.0, "z": -90.0},
        "mid3": {"x": 0.0, "y": 0.0, "z": -65.0},
        "ring1": {"x": 0.0, "y": 0.0, "z": -85.0},
        "ring2": {"x": 0.0, "y": 0.0, "z": -90.0},
        "ring3": {"x": 0.0, "y": 0.0, "z": -65.0},
        "pinky1": {"x": 0.0, "y": 0.0, "z": -85.0},
        "pinky2": {"x": 0.0, "y": 0.0, "z": -90.0},
        "pinky3": {"x": 0.0, "y": 0.0, "z": -65.0},
    },
}


def clamp_value(val: float, bounds: Tuple[float, float]) -> Tuple[float, bool]:
    """Clamp a scalar angle to [min, max] and return (clamped_value, was_clamped)."""
    lo, hi = bounds
    if val < lo:
        return lo, True
    if val > hi:
        return hi, True
    return val, False


def expand_hand_preset(side: str, preset_name: str) -> Dict[str, Dict[str, float]]:
    """Expand a named hand preset ('l' or 'r') into per-bone rotation dicts."""
    side_norm = side.lower()
    if side_norm not in ("l", "r"):
        raise ValueError(f"Invalid hand side {side!r}; expected 'l' or 'r'.")

    key = preset_name.strip().lower().replace("-", "_").replace(" ", "_")
    alias_map = {
        "open": "open_spread",
        "open_a": "open_spread",
        "open_hand": "open_spread",
        "spread": "open_spread",
        "splay": "open_spread",
        "relax": "relaxed",
        "relax_open": "open_spread",
        "closed": "fist",
        "clenched": "fist",
    }
    key = alias_map.get(key, key)
    if key not in HAND_PRESETS:
        available = ", ".join(sorted(HAND_PRESETS))
        raise ValueError(f"Unknown hand preset {preset_name!r}. Available: {available}")

    result: Dict[str, Dict[str, float]] = {}
    sign = 1.0 if side_norm == "l" else -1.0
    for suffix, angles in HAND_PRESETS[key].items():
        bone = f"{side_norm}_{suffix}"
        result[bone] = {
            "x": float(angles.get("x", 0.0)),
            "y": float(angles.get("y", 0.0)) * sign,
            "z": float(angles.get("z", 0.0)) * sign,
        }
    return result


def validate_and_clamp_pose(
    bone_rotations: Dict[str, Dict[str, float]],
    clamp_limits: bool = True,
) -> Tuple[Dict[str, Dict[str, float]], List[str]]:
    """Validate Genesis 9 bone names (mapping G8 aliases) and optionally clamp angles.

    Returns (normalized_rotations, warnings).
    """
    normalized: Dict[str, Dict[str, float]] = {}
    warnings: List[str] = []

    for raw_name, axes in bone_rotations.items():
        bone_name = G8_TO_G9_ALIASES.get(raw_name, raw_name)
        spec = G9_BONES.get(bone_name)
        cleaned: Dict[str, float] = {}
        for axis_key in ("x", "y", "z"):
            if axis_key not in axes:
                continue
            val = float(axes[axis_key])
            if spec is not None and clamp_limits:
                bounds = getattr(spec, f"{axis_key}_limits")
                clamped_val, did_clamp = clamp_value(val, bounds)
                if did_clamp:
                    warnings.append(
                        f"{bone_name}.{axis_key}={val:.1f} clamped to {clamped_val:.1f} (limits {bounds})"
                    )
                val = clamped_val
            cleaned[axis_key] = round(val, 3)

        if spec is None:
            warnings.append(f"Bone {bone_name!r} is not in standard Genesis 9 map; passing through raw.")
        if cleaned:
            normalized[bone_name] = cleaned

    return normalized, warnings


def get_rig_documentation(groups: Optional[Iterable[str]] = None) -> List[Dict[str, object]]:
    """Return structured documentation of Genesis 9 bones, limits, and axis notes."""
    group_filter = set(groups) if groups else None
    docs: List[Dict[str, object]] = []
    for spec in G9_BONES.values():
        if group_filter and spec.group not in group_filter:
            continue
        docs.append(
            {
                "bone": spec.name,
                "parent": spec.parent,
                "group": spec.group,
                "limits": {
                    "x": list(spec.x_limits),
                    "y": list(spec.y_limits),
                    "z": list(spec.z_limits),
                },
                "notes": spec.axis_notes,
            }
        )
    return docs
