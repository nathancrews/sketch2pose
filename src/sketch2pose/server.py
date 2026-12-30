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

"""Standalone Sketch2Pose FastMCP Service for DAZ Studio (Genesis 9 & general figures)."""

from __future__ import annotations

import argparse
import base64
import ctypes
import os
import threading
from pathlib import Path
from typing import Any, Dict, List, Optional

try:
    from mcp.server.fastmcp import FastMCP
except ImportError:
    from mcp.server.mcpserver import MCPServer as FastMCP  # type: ignore[no-redef]
from mcp.types import ImageContent, TextContent
from PIL import Image, ImageDraw

from sketch2pose.daz_bridge import DazBridgeClient
from sketch2pose.g9_rig import (
    HAND_PRESETS,
    expand_hand_preset,
    get_rig_documentation,
    validate_and_clamp_pose,
)
from sketch2pose.python_runner import PythonScriptRunner


def canonical_keypoints(keypoints: Dict[str, Any]) -> Dict[str, List[float]]:
    """Coerce keypoint values to [u, v] (name normalization is done once, in the C++ landmark atlas)."""
    out: Dict[str, List[float]] = {}
    for name, value in keypoints.items():
        if isinstance(value, dict):
            value = value.get("uv")
        if isinstance(value, (list, tuple)) and len(value) >= 2:
            out[str(name)] = [float(value[0]), float(value[1])]
    return out


class Sketch2PoseService:
    """Encapsulates Sketch2Pose MCP operations against the DAZ Studio Scene Bridge."""

    def __init__(
        self,
        bridge: Optional[DazBridgeClient] = None,
        python_runner: Optional[PythonScriptRunner] = None,
    ) -> None:
        self.bridge = bridge or DazBridgeClient()
        self.python_runner = python_runner or PythonScriptRunner(self.bridge.http_url)
        self._last_confirmed_keypoints: Dict[str, List[float]] = {}
        self._last_visibility: Dict[str, str] = {}
        self._last_framing: str = ""
        self._last_pose_intent: Dict[str, Any] = {}
        self._last_depth_hints: Dict[str, Dict[str, Any]] = {}
        self._last_yaw_deg: Optional[float] = None
        self._last_pitch_deg: Optional[float] = None

    def get_bridge_status(self) -> Dict[str, Any]:
        heartbeat = self.bridge.read_heartbeat()
        if heartbeat.get("alive"):
            try:
                live = self.bridge.send_command("get_status", timeout_sec=3.0)
                return {"connected": True, "heartbeat": heartbeat, "scene": live}
            except Exception as exc:
                return {"connected": False, "heartbeat": heartbeat, "error": str(exc)}
        return {
            "connected": False,
            "heartbeat": heartbeat,
            "bridge_dir": str(self.bridge.bridge_dir),
            "instructions": "Launch DAZ Studio 6 with dsp_sketch2pose.dll installed (or run daz_bridge/daz_mcp_bridge.dsa).",
        }

    def _compact_joint_summary(self, figure_name: str = "") -> Dict[str, Any]:
        key_bones = [
            "head", "neck1", "spine4",
            "l_shoulder", "l_upperarm", "l_forearm", "l_hand", "l_mid3",
            "r_shoulder", "r_upperarm", "r_forearm", "r_hand", "r_mid3",
            "l_shin", "l_foot", "r_shin", "r_foot",
        ]
        try:
            res = self.bridge.send_command("get_joint_positions", {"figure_name": figure_name, "bones": key_bones})
            joints = res.get("joints", {})
            compact_joints: Dict[str, Any] = {}
            for b, info in joints.items():
                compact_joints[b] = {
                    "screenPos": info.get("screenPos"),
                    "wsPos": info.get("wsPos"),
                    "localRot": info.get("localRot"),
                }
            return {
                "poseValid": res.get("poseValid", True),
                "violations": res.get("violations", []),
                "poseSummary": res.get("poseSummary", {}),
                "joints": compact_joints,
            }
        except Exception:
            return {}

    def _safe_preview_output_path(self, output_path: str, default_name: str) -> Path:
        if not output_path:
            return self.bridge.bridge_dir / default_name
        p = Path(output_path)
        if not p.is_absolute():
            return (self.bridge.bridge_dir / p).resolve()
        resolved = p.resolve()
        repo_root = Path(__file__).resolve().parents[2]
        if resolved == repo_root or repo_root in resolved.parents:
            return (self.bridge.bridge_dir / "previews" / resolved.name).resolve()
        return resolved

    def render_viewport_preview(self, output_path: str = "") -> List[Any]:
        target = str(self._safe_preview_output_path(output_path, "viewport_preview.png").resolve())
        Path(target).parent.mkdir(parents=True, exist_ok=True)
        res = self.bridge.send_command("render_viewport_preview", {"output_path": target}, timeout_sec=15.0)
        b64 = base64.b64encode(Path(target).read_bytes()).decode("ascii")
        telemetry = self._compact_joint_summary()
        return [
            TextContent(
                type="text",
                text=(
                    f"Viewport captured to {target}: {res}\n"
                    f"DAZ Pose Valid: {telemetry.get('poseValid', True)}, Violations: {telemetry.get('violations', [])}\n"
                    f"DAZ Pose Summary: {telemetry.get('poseSummary', {})}\n"
                    f"DAZ Joint Positions (screenPos [u,v], wsPos cm, localRot deg): {telemetry.get('joints', {})}"
                ),
            ),
            ImageContent(type="image", data=b64, mimeType="image/png"),
        ]

    def set_sketch_frame(self, sketch_path: str) -> Dict[str, Any]:
        """Tell the DAZ bridge the reference image aspect so [u, v] keypoints keep image proportions."""
        sketch_file = Path(sketch_path)
        if not sketch_path or not sketch_file.exists():
            return {}
        with Image.open(sketch_file) as im:
            w, h = im.size
        try:
            return self.bridge.send_command("set_sketch_frame", {"width": w, "height": h})
        except Exception:
            return {}

    def annotate_sketch_keypoints(
        self,
        sketch_path: str,
        keypoints: Dict[str, Any],
        output_path: str = "",
        visibility: Optional[Dict[str, str]] = None,
        framing: str = "",
        pose_intent: Optional[Dict[str, Any]] = None,
        depth_hints: Optional[Dict[str, Dict[str, Any]]] = None,
        yaw_deg: Optional[float] = None,
        pitch_deg: Optional[float] = None,
    ) -> List[Any]:
        sketch_file = Path(sketch_path)
        if not sketch_file.exists():
            raise FileNotFoundError(f"Sketch image not found: {sketch_path}")

        cleaned = canonical_keypoints(keypoints)
        norm_framing = str(framing or "").strip().lower()
        if norm_framing in ("bust", "upper_body"):
            for offscreen_kp in ("r_knee", "r_ankle", "r_toe", "l_knee", "l_ankle", "l_toe"):
                cleaned.pop(offscreen_kp, None)
        if norm_framing == "bust":
            for hip_kp in ("r_hip", "l_hip", "hip"):
                cleaned.pop(hip_kp, None)

        self._last_confirmed_keypoints = cleaned
        self._last_visibility = dict(visibility or {})
        self._last_framing = norm_framing
        self._last_pose_intent = dict(pose_intent or {})
        self._last_depth_hints = dict(depth_hints or {})
        self._last_yaw_deg = yaw_deg
        self._last_pitch_deg = pitch_deg

        self.set_sketch_frame(sketch_path)
        out_file = self._safe_preview_output_path(output_path, "sketch_keypoints_preview.png")
        out_file.parent.mkdir(parents=True, exist_ok=True)

        with Image.open(sketch_file).convert("RGB") as img:
            w, h = img.size
            scale = min(1.0, 960.0 / max(1, h))
            if scale < 1.0:
                img = img.resize((max(1, int(round(w * scale))), max(1, int(round(h * scale)))), Image.Resampling.LANCZOS)
                w, h = img.size

            draw = ImageDraw.Draw(img)
            for frac in (0.25, 0.5, 0.75):
                gx = int(round(w * frac))
                gy = int(round(h * frac))
                draw.line([(gx, 0), (gx, h)], fill=(80, 140, 220), width=1)
                draw.line([(0, gy), (w, gy)], fill=(80, 140, 220), width=1)

            def to_px(uv: List[float]) -> tuple[int, int]:
                return (
                    int(round(max(0.0, min(1.0, float(uv[0]))) * w)),
                    int(round(max(0.0, min(1.0, float(uv[1]))) * h)),
                )

            chains = [
                (("hip", "chest", "neck_base", "head_top"), (255, 220, 60)),
                (("r_shoulder", "chest", "l_shoulder"), (255, 205, 80)),
                (("head_top", "nose", "chin"), (255, 190, 90)),
                (("head_top", "ear_l", "chin"), (255, 190, 90)),
                (("head_top", "ear_r", "chin"), (255, 190, 90)),
                (("ear_l", "nose"), (255, 190, 90)),
                (("ear_r", "nose"), (255, 190, 90)),
                (("r_shoulder", "r_elbow", "r_wrist", "r_fingertip"), (0, 220, 255)),
                (("r_wrist", "r_thumb_tip"), (0, 200, 255)),
                (("r_wrist", "r_index_tip"), (0, 200, 255)),
                (("r_wrist", "r_mid_tip"), (0, 200, 255)),
                (("r_wrist", "r_ring_tip"), (0, 200, 255)),
                (("r_wrist", "r_pinky_tip"), (0, 200, 255)),
                (("l_shoulder", "l_elbow", "l_wrist", "l_fingertip"), (50, 240, 120)),
                (("l_wrist", "l_thumb_tip"), (50, 240, 120)),
                (("l_wrist", "l_index_tip"), (50, 240, 120)),
                (("l_wrist", "l_mid_tip"), (50, 240, 120)),
                (("l_wrist", "l_ring_tip"), (50, 240, 120)),
                (("l_wrist", "l_pinky_tip"), (50, 240, 120)),
                (("hip", "r_knee", "r_ankle", "r_toe"), (0, 220, 255)),
                (("hip", "l_knee", "l_ankle", "l_toe"), (50, 240, 120)),
            ]
            for chain, color in chains:
                pts = [to_px(cleaned[k]) for k in chain if k in cleaned and len(cleaned[k]) >= 2]
                if len(pts) >= 2:
                    draw.line(pts, fill=color, width=max(2, w // 220))

            r = max(5, w // 95)
            placed_boxes: List[tuple[int, int, int, int]] = []
            for name, uv in cleaned.items():
                if not isinstance(uv, (list, tuple)) or len(uv) < 2:
                    continue
                px, py = to_px(uv)
                draw.ellipse([px - r - 2, py - r - 2, px + r + 2, py + r + 2], fill=(15, 23, 42))
                draw.ellipse([px - r, py - r, px + r, py + r], fill=(34, 197, 94))
                label = name.upper() + {"guess": "?", "occluded": "~"}.get((self._last_visibility or {}).get(name, ""), "")
                lw = len(label) * 7 + 6
                lh = 14
                tx = min(w - lw - 4, px + r + 4)
                ty = max(4, py - r - 4)
                for _ in range(6):
                    cand = (tx - 2, ty - 1, tx + lw, ty + lh)
                    overlaps = any(
                        not (cand[2] < b[0] or cand[0] > b[2] or cand[3] < b[1] or cand[1] > b[3])
                        for b in placed_boxes
                    )
                    if not overlaps:
                        break
                    ty = min(h - lh - 4, ty + lh + 3)
                placed_boxes.append((tx - 2, ty - 1, tx + lw, ty + lh))
                draw.rectangle([tx - 2, ty - 1, tx + lw, ty + lh], fill=(15, 23, 42))
                draw.text((tx + 1, ty + 1), label, fill=(220, 255, 220))

            img.save(out_file)

        launch_msg = "Host will open the Unified 2D/3D Pose Editor for the user."
        try:
            heartbeat = self.bridge.read_heartbeat()
            if heartbeat.get("alive"):
                launch_payload: Dict[str, Any] = {
                    "sketch_path": str(sketch_file),
                    "keypoints": cleaned,
                    "visibility": dict(visibility or {}),
                    "save_as": "last",
                    "rounds": 2,
                }
                if norm_framing:
                    launch_payload["framing"] = norm_framing
                if pose_intent:
                    launch_payload["pose_intent"] = dict(pose_intent)
                if depth_hints:
                    launch_payload["depth_hints"] = dict(depth_hints)
                if yaw_deg is not None:
                    launch_payload["yaw_deg"] = yaw_deg
                if pitch_deg is not None:
                    launch_payload["pitch_deg"] = pitch_deg
                launch_resp = self.bridge.send_command("launch_pose_editor", launch_payload, timeout_sec=60.0)
                if launch_resp.get("editor_opened"):
                    launch_msg = (
                        f"Initial 3D solve applied (meanErr={launch_resp.get('meanErr')}, "
                        f"worstErr={launch_resp.get('worstErr')}, doc={launch_resp.get('document_saved_to')}) "
                        "and Unified 2D/3D Pose Editor opened in DAZ Studio for user refinement."
                    )
        except Exception:
            pass

        b64 = base64.b64encode(out_file.read_bytes()).decode("ascii")
        return [
            TextContent(
                type="text",
                text=(
                    f"Annotated sketch keypoints saved to {out_file.resolve()} ({len(cleaned)} joints, framing={norm_framing or 'auto'}). "
                    f"Keypoints: {cleaned}\n"
                    f"{launch_msg}"
                ),
            ),
            ImageContent(type="image", data=b64, mimeType="image/png"),
        ]

    def render_comparison_preview(
        self,
        sketch_path: str,
        output_path: str = "",
        target_keypoints: Optional[Dict[str, List[float]]] = None,
    ) -> List[Any]:
        sketch_file = Path(sketch_path)
        if not sketch_file.exists():
            raise FileNotFoundError(f"Sketch image not found: {sketch_path}")

        self.set_sketch_frame(sketch_path)
        raw_render = self.bridge.bridge_dir / "viewport_preview_raw.png"
        raw_render.parent.mkdir(parents=True, exist_ok=True)
        self.bridge.send_command("render_viewport_preview", {"output_path": str(raw_render.resolve())}, timeout_sec=15.0)

        out_file = self._safe_preview_output_path(output_path, "comparison_preview.png")
        out_file.parent.mkdir(parents=True, exist_ok=True)

        telemetry = self._compact_joint_summary()
        joints = telemetry.get("joints", {})
        kp_map = target_keypoints if target_keypoints else self._last_confirmed_keypoints
        lm_res: Dict[str, Any] = {}
        uv_rect: Optional[Dict[str, float]] = None
        try:
            lm_resp = self.bridge.send_command(
                "get_landmark_positions", {"names": list(kp_map.keys()) if kp_map else ["hip"]}
            )
            lm_res = lm_resp.get("landmarks", {}) or {}
            uv_rect = lm_resp.get("uvRect")
        except Exception:
            lm_res = {}
        deltas: List[Dict[str, Any]] = []

        with Image.open(sketch_file).convert("RGB") as sk_img, Image.open(raw_render).convert("RGB") as dz_img:
            target_h = 720
            if uv_rect:
                crop_w, crop_h = dz_img.size
                dz_img = dz_img.crop((
                    int(round(uv_rect["x"] * crop_w)),
                    int(round(uv_rect["y"] * crop_h)),
                    int(round((uv_rect["x"] + uv_rect["w"]) * crop_w)),
                    int(round((uv_rect["y"] + uv_rect["h"]) * crop_h)),
                ))
            sk_w = int(round(sk_img.width * (target_h / max(1, sk_img.height))))
            dz_w = int(round(dz_img.width * (target_h / max(1, dz_img.height))))
            sk_res = sk_img.resize((sk_w, target_h), Image.Resampling.LANCZOS)
            dz_res = dz_img.resize((dz_w, target_h), Image.Resampling.LANCZOS)

            canvas = Image.new("RGB", (sk_w + dz_w, target_h), (32, 32, 32))
            canvas.paste(sk_res, (0, 0))
            canvas.paste(dz_res, (sk_w, 0))

            draw = ImageDraw.Draw(canvas)
            for panel_x, panel_w in ((0, sk_w), (sk_w, dz_w)):
                for frac in (0.25, 0.5, 0.75):
                    gx = panel_x + int(panel_w * frac)
                    gy = int(target_h * frac)
                    draw.line([(gx, 0), (gx, target_h)], fill=(90, 140, 220), width=1)
                    draw.line([(panel_x, gy), (panel_x + panel_w, gy)], fill=(90, 140, 220), width=1)

            if kp_map:
                for kp_name, uv in kp_map.items():
                    if not isinstance(uv, (list, tuple)) or len(uv) < 2:
                        continue
                    tu, tv = float(uv[0]), float(uv[1])
                    tx = sk_w + int(round(tu * dz_w))
                    ty = int(round(tv * target_h))
                    draw.ellipse([tx - 6, ty - 6, tx + 6, ty + 6], outline=(34, 197, 94), width=2)
                    lm = lm_res.get(kp_name)
                    bone_name = lm.get("atlas") if lm else None
                    if lm and lm.get("screenPos"):
                        au, av = lm["screenPos"]
                        ax = sk_w + int(round(float(au) * dz_w))
                        ay = int(round(float(av) * target_h))
                        du = round(tu - float(au), 4)
                        dv = round(tv - float(av), 4)
                        err = round(max(abs(du), abs(dv)), 4)
                        deltas.append({
                            "keypoint": kp_name,
                            "bone": bone_name,
                            "target": [round(tu, 4), round(tv, 4)],
                            "actual": [round(float(au), 4), round(float(av), 4)],
                            "du": du,
                            "dv": dv,
                            "maxAbsErr": err,
                        })
                        if err > 0.03:
                            draw.line([(ax, ay), (tx, ty)], fill=(255, 90, 90), width=2)
                        draw.ellipse([ax - 4, ay - 4, ax + 4, ay + 4], fill=(255, 165, 0))

            draw.line([(sk_w, 0), (sk_w, target_h)], fill=(255, 200, 60), width=3)
            canvas.save(out_file)

        deltas.sort(key=lambda d: d["maxAbsErr"], reverse=True)
        max_err = deltas[0]["maxAbsErr"] if deltas else None
        b64 = base64.b64encode(out_file.read_bytes()).decode("ascii")
        delta_line = f"\nKeypoint Deltas (maxError={max_err}, target-actual): {deltas}" if deltas else ""
        return [
            TextContent(
                type="text",
                text=(
                    f"Side-by-side comparison saved to {out_file.resolve()} ({sk_w + dz_w}x{target_h}). "
                    f"Left=Sketch, Right=DAZ Viewport (green ring=target keypoint, orange dot=DAZ actual, red line=error).\n"
                    f"DAZ Pose Valid: {telemetry.get('poseValid', True)}, Violations: {telemetry.get('violations', [])}\n"
                    f"DAZ Pose Summary: {telemetry.get('poseSummary', {})}{delta_line}\n"
                    f"DAZ Joint Positions (screenPos [u,v] on 0.25/0.50/0.75 grid, wsPos cm, localRot deg): {joints}"
                ),
            ),
            ImageContent(type="image", data=b64, mimeType="image/png"),
        ]


mcp = FastMCP("sketch2pose")
_service = Sketch2PoseService()


@mcp.tool()
def get_bridge_status() -> Dict[str, Any]:
    """Check DAZ Studio Scene Bridge connectivity and list figures currently in the active scene."""
    return _service.get_bridge_status()


@mcp.tool()
def list_content_models(query: str = "Genesis 9", limit: int = 25) -> Dict[str, Any]:
    """Search the DAZ Studio Content Library for .duf character/figure presets matching query."""
    return _service.bridge.send_command("list_content_models", {"query": query, "limit": limit}, timeout_sec=15.0)


@mcp.tool()
def select_or_load_model(figure_name_or_path: str, replace_existing: bool = True) -> Dict[str, Any]:
    """Select an existing primary figure in the DAZ scene by name/label, or load a .duf character file (replacing any existing overlapping figure unless replace_existing=False)."""
    return _service.bridge.send_command(
        "select_or_load_model",
        {"figure_name_or_path": figure_name_or_path, "replace_existing": replace_existing},
        timeout_sec=30.0,
    )


@mcp.tool()
def annotate_sketch_keypoints(
    sketch_path: str,
    keypoints: Dict[str, List[float]],
    output_path: str = "",
    visibility: Optional[Dict[str, str]] = None,
    framing: str = "",
    pose_intent: Optional[Dict[str, Any]] = None,
    depth_hints: Optional[Dict[str, Dict[str, Any]]] = None,
    yaw_deg: Optional[float] = None,
    pitch_deg: Optional[float] = None,
) -> List[Any]:
    """Identify 2D anatomical landmarks and 3D cues from the sketch/photo so the host can run initial 3D fitting and open the Unified 2D/3D Pose Editor.

    Args:
        sketch_path: Path to the original sketch/reference image.
        keypoints: Mapping of landmark name to normalized [u, v] for VISIBLE joints only (never hallucinate off-screen parts): 4 smart head landmarks (`head_top`, `ear_l`/`ear_r`, `nose`, `chin`, plus `eye_l`/`eye_r` only if ears aren't visible on front view), torso (`neck_base`, `chest`, `hip`, `l_hip`, `r_hip`), internal arm/leg pivots (`*_shoulder`, `*_elbow`, `*_wrist`, `*_knee`, `*_ankle`, `*_toe`), and all 5 digit tips per visible hand (`*_thumb_tip..*_pinky_tip`).
        visibility: Optional map of joint name to 'visible', 'occluded', or 'guess'.
        framing: 'bust', 'upper_body', or 'full_body'.
        pose_intent: Optional 3D lean cues (`head_pitch_deg`, `torso_pitch_deg`, `torso_tilt_on_screen_deg`, `head_facing_on_screen`, `head_tilt_on_screen_deg`).
        depth_hints: Optional limb depth/palm/foot cues, e.g. {"right_arm": {"elbow_toward_camera": false, "hand_toward_camera": true, "palm_toward_camera": true}, "left_leg": {"knee_toward_camera": true, "foot_flat": false}}.
        yaw_deg: Initial camera yaw estimate in degrees (0 = front, +90 = figure faces viewer-left, -90 = viewer-right, 180 = back).
        pitch_deg: Initial camera pitch estimate in degrees (<0 = below looking up, >0 = above looking down).
    """
    return _service.annotate_sketch_keypoints(
        sketch_path=sketch_path,
        keypoints=keypoints,
        output_path=output_path,
        visibility=visibility,
        framing=framing,
        pose_intent=pose_intent,
        depth_hints=depth_hints,
        yaw_deg=yaw_deg,
        pitch_deg=pitch_deg,
    )


@mcp.tool()
def solve_pose(
    keypoints: Optional[Dict[str, Any]] = None,
    sketch_path: str = "",
    yaw_deg: Optional[float] = None,
    pitch_deg: Optional[float] = None,
    framing: str = "",
    pose_intent: Optional[Dict[str, Any]] = None,
    visibility: Optional[Dict[str, str]] = None,
    depth_hints: Optional[Dict[str, Dict[str, Any]]] = None,
    user_rotations: Optional[Dict[str, Dict[str, float]]] = None,
    rounds: int = 2,
    freeze_camera: bool = False,
    document_path: str = "",
    save_as: str = "last",
    figure_name: str = "",
) -> Dict[str, Any]:
    """Solve camera and full-body 3D pose jointly from 2D keypoints, framing, pose_intent, depth_hints, and optional user_rotations.

    Returns the fitted camera, per-keypoint residuals (worst first), warnings, and a pose_document saved to disk. To refine an existing pose, edit keypoints/depth_hints/user_rotations and pass document_path=... (or update interactively in the Unified 2D/3D Pose Editor).
    """
    effective_framing = framing or _service._last_framing
    effective_intent = pose_intent if pose_intent is not None else (_service._last_pose_intent or None)
    effective_hints = depth_hints if depth_hints is not None else (_service._last_depth_hints or None)
    effective_yaw = yaw_deg if yaw_deg is not None else _service._last_yaw_deg
    effective_pitch = pitch_deg if pitch_deg is not None else _service._last_pitch_deg
    payload: Dict[str, Any] = {"rounds": rounds, "freeze_camera": freeze_camera, "save_as": save_as}
    optional: Dict[str, Any] = {
        "keypoints": keypoints,
        "sketch_path": sketch_path,
        "yaw_deg": effective_yaw,
        "pitch_deg": effective_pitch,
        "framing": effective_framing,
        "pose_intent": effective_intent,
        "visibility": visibility,
        "depth_hints": effective_hints,
        "user_rotations": user_rotations,
        "document_path": document_path,
        "figure_name": figure_name,
    }
    payload.update({k: v for k, v in optional.items() if v not in (None, "", {})})
    return _service.bridge.send_command("solve_pose", payload, timeout_sec=120.0)


@mcp.tool()
def capture_pose_document(save_as: str = "captured", figure_name: str = "") -> Dict[str, Any]:
    """Read the figure's CURRENT joint angles and camera from DAZ (including any manual tweaks) into a pose document saved to disk."""
    return _service.bridge.send_command(
        "capture_pose_document", {"save_as": save_as, "figure_name": figure_name}, timeout_sec=30.0
    )


@mcp.tool()
def render_viewport_preview(output_path: str = "") -> List[Any]:
    """Capture the current DAZ Studio 3D viewport to a PNG image and return it visually."""
    return _service.render_viewport_preview(output_path=output_path)


@mcp.tool()
def render_comparison_preview(
    sketch_path: str,
    output_path: str = "",
    target_keypoints: Optional[Dict[str, List[float]]] = None,
) -> List[Any]:
    """Capture the DAZ viewport, composite a side-by-side (sketch | DAZ render) PNG with target keypoint deltas, and return telemetry."""
    return _service.render_comparison_preview(
        sketch_path=sketch_path,
        output_path=output_path,
        target_keypoints=target_keypoints,
    )


@mcp.tool()
def reset_pose(figure_name: str = "") -> Dict[str, Any]:
    """Reset all bone rotations and hip translation on the target figure to default A-pose."""
    return _service.bridge.send_command("reset_pose", {"figure_name": figure_name})


@mcp.tool()
def get_rig_reference(groups: Optional[List[str]] = None) -> Dict[str, Any]:
    """Return Genesis 9 bone names, rotation axis conventions, joint limits, and available hand presets."""
    return {
        "ok": True,
        "hand_presets": sorted(HAND_PRESETS.keys()),
        "bones": get_rig_documentation(groups=groups),
    }


@mcp.tool()
def get_pose_state(
    bones: Optional[List[str]] = None,
    include_skeleton: bool = False,
    figure_name: str = "",
) -> Dict[str, Any]:
    """Inspect the active figure's live joint rotations, world positions, screen coordinates, limits, and collision state."""
    if include_skeleton:
        return _service.bridge.send_command("get_figure_skeleton", {"figure_name": figure_name})
    payload: Dict[str, Any] = {"figure_name": figure_name}
    if bones:
        payload["bones"] = list(bones)
    return _service.bridge.send_command("get_joint_positions", payload)


@mcp.tool()
def apply_pose(
    bone_rotations: Optional[Dict[str, Dict[str, float]]] = None,
    hip_translation: Optional[Dict[str, float]] = None,
    left_hand_preset: str = "",
    right_hand_preset: str = "",
    pose_intent: Optional[Dict[str, Any]] = None,
    reset_first: bool = False,
    clamp_limits: bool = True,
    figure_name: str = "",
) -> Dict[str, Any]:
    """Apply bone rotations, hip translation, hand presets (open_relaxed, open_spread, fist, point_index, grip, cupped), or semantic pose_intent directly inside Undo/Redo."""
    merged_rotations: Dict[str, Dict[str, float]] = {}
    if left_hand_preset.strip():
        merged_rotations.update(expand_hand_preset("l", left_hand_preset.strip()))
    if right_hand_preset.strip():
        merged_rotations.update(expand_hand_preset("r", right_hand_preset.strip()))
    if isinstance(bone_rotations, dict):
        for bone_name, axes in bone_rotations.items():
            if isinstance(axes, dict):
                merged_rotations[str(bone_name)] = dict(axes)

    clamped, warnings = validate_and_clamp_pose(merged_rotations, clamp_limits=clamp_limits)
    payload: Dict[str, Any] = {
        "figure_name": figure_name,
        "reset_first": bool(reset_first),
        "bone_rotations": clamped,
    }
    if isinstance(hip_translation, dict) and hip_translation:
        payload["hip_translation"] = {
            k: float(v) for k, v in hip_translation.items() if k in ("x", "y", "z")
        }
    if isinstance(pose_intent, dict) and pose_intent:
        payload["pose_intent"] = pose_intent

    resp = _service.bridge.send_command("apply_pose", payload, timeout_sec=15.0)
    if warnings and isinstance(resp, dict):
        resp["warnings"] = warnings
    return resp


@mcp.tool()
def pose_limb_ik(
    limb: str,
    target_pos: Optional[List[float]] = None,
    relative_to: str = "",
    offset: Optional[List[float]] = None,
    screen_uv: Optional[List[float]] = None,
    depth_offset_cm: float = 0.0,
    keep_clavicle: bool = False,
    figure_name: str = "",
) -> Dict[str, Any]:
    """Move left_arm, right_arm, left_leg, or right_leg via 2-bone IK to world target_pos [x,y,z], relative_to+offset, or screen_uv [u,v]."""
    payload: Dict[str, Any] = {
        "limb": limb,
        "keep_clavicle": bool(keep_clavicle),
        "figure_name": figure_name,
    }
    if target_pos is not None:
        payload["target_pos"] = list(target_pos)
    if relative_to.strip():
        payload["relative_to"] = relative_to.strip()
        if offset is not None:
            payload["offset"] = list(offset)
    if screen_uv is not None:
        payload["screen_uv"] = list(screen_uv)
        payload["depth_offset_cm"] = float(depth_offset_cm)
    return _service.bridge.send_command("pose_limb_ik", payload, timeout_sec=15.0)


@mcp.tool()
def set_camera_view(
    preset: str = "three_quarter",
    framing: str = "",
    focus_bone: str = "",
    yaw_deg: Optional[float] = None,
    pitch_deg: Optional[float] = None,
    distance_cm: Optional[float] = None,
    zoom_factor: Optional[float] = None,
    focal_length_mm: Optional[float] = None,
    figure_name: str = "",
) -> Dict[str, Any]:
    """Frame the active DAZ camera using presets (front, three_quarter, side_left, side_right, back, face_closeup, upper_body_front, frame_figure) or explicit yaw/pitch/distance."""
    payload: Dict[str, Any] = {
        "preset": preset,
        "figure_name": figure_name,
    }
    if framing.strip():
        payload["framing"] = framing.strip()
    if focus_bone.strip():
        payload["focus_bone"] = focus_bone.strip()
    if yaw_deg is not None:
        payload["yaw_deg"] = float(yaw_deg)
    if pitch_deg is not None:
        payload["pitch_deg"] = float(pitch_deg)
    if distance_cm is not None:
        payload["distance_cm"] = float(distance_cm)
    if zoom_factor is not None:
        payload["zoom_factor"] = float(zoom_factor)
    if focal_length_mm is not None:
        payload["focal_length_mm"] = float(focal_length_mm)
    return _service.bridge.send_command("set_camera_view", payload, timeout_sec=15.0)


@mcp.tool()
def navigate_camera(
    orbit_yaw_deg: float = 0.0,
    orbit_pitch_deg: float = 0.0,
    pan_right_cm: float = 0.0,
    pan_up_cm: float = 0.0,
    dolly_cm: float = 0.0,
    zoom_factor: Optional[float] = None,
    focus_bone: str = "",
    focus_center: bool = False,
    focal_length_mm: Optional[float] = None,
    figure_name: str = "",
) -> Dict[str, Any]:
    """Adjust the active DAZ camera relatively (orbit, pan, dolly/zoom, focus on a bone or figure center)."""
    payload: Dict[str, Any] = {
        "orbit_yaw_deg": float(orbit_yaw_deg),
        "orbit_pitch_deg": float(orbit_pitch_deg),
        "pan_right_cm": float(pan_right_cm),
        "pan_up_cm": float(pan_up_cm),
        "dolly_cm": float(dolly_cm),
        "focus_center": bool(focus_center),
        "figure_name": figure_name,
    }
    if focus_bone.strip():
        payload["focus_bone"] = focus_bone.strip()
    if zoom_factor is not None:
        payload["zoom_factor"] = float(zoom_factor)
    if focal_length_mm is not None:
        payload["focal_length_mm"] = float(focal_length_mm)
    return _service.bridge.send_command("navigate_camera", payload, timeout_sec=15.0)


@mcp.tool()
def run_daz_script(script: str = "", script_path: str = "") -> Dict[str, Any]:
    """Execute a native DAZ Script (.dsa / QtScript) on DAZ Studio's main thread inside an Undo/Redo hold."""
    return _service.bridge.send_command(
        "run_daz_script",
        {"script": script, "script_path": script_path},
        timeout_sec=30.0,
    )


@mcp.prompt()
def sketch_to_pose_workflow() -> str:
    """Streamlined workflow for translating a 2D image into a posed 3D figure."""
    return (
        "1. If no figure is active (`get_bridge_status`), call `list_content_models` + `select_or_load_model` ONCE.\n"
        "2. Inspect the gridded 2D image and call `annotate_sketch_keypoints(sketch_path=..., keypoints={...}, visibility={...}, framing=..., pose_intent={...}, depth_hints={...}, yaw_deg=..., pitch_deg=...)` ONCE for visible landmarks only, then stop.\n"
        "3. The host immediately runs the initial 3D solve and opens the Unified 2D/3D Pose Editor for user refinement and final acceptance."
    )


def _start_parent_watchdog(parent_pid: int) -> None:
    """Exit cleanly if the hosting DAZ Studio process terminates or crashes."""
    if parent_pid <= 0 or os.name != "nt":
        return

    def _watch() -> None:
        SYNCHRONIZE = 0x00100000
        INFINITE = 0xFFFFFFFF
        kernel32 = ctypes.windll.kernel32
        handle = kernel32.OpenProcess(SYNCHRONIZE, False, int(parent_pid))
        if handle:
            try:
                kernel32.WaitForSingleObject(handle, INFINITE)
            finally:
                kernel32.CloseHandle(handle)
            os._exit(0)

    t = threading.Thread(target=_watch, name="daz-parent-watchdog", daemon=True)
    t.start()


def main() -> None:
    parser = argparse.ArgumentParser(description="Sketch2Pose MCP Server")
    parser.add_argument(
        "--transport",
        choices=["stdio", "streamable-http", "sse"],
        default=os.environ.get("SKETCH2POSE_MCP_TRANSPORT", "stdio"),
    )
    parser.add_argument("--host", default=os.environ.get("SKETCH2POSE_MCP_HOST", "127.0.0.1"))
    parser.add_argument("--port", type=int, default=int(os.environ.get("SKETCH2POSE_MCP_PORT", "18491")))
    parser.add_argument("--parent-pid", type=int, default=int(os.environ.get("SKETCH2POSE_PARENT_PID", "0")))
    args, _unknown = parser.parse_known_args()

    if args.parent_pid > 0:
        _start_parent_watchdog(args.parent_pid)

    if args.transport != "stdio":
        mcp.settings.host = args.host
        mcp.settings.port = args.port
        mcp.settings.streamable_http_path = "/mcp"

    mcp.run(transport=args.transport)


if __name__ == "__main__":
    main()
