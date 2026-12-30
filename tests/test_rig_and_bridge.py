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

"""Unit tests for Genesis 9 rig validation, hand presets, pose estimator, and IPC bridge."""

from __future__ import annotations

import json
import threading
import time
from pathlib import Path

from sketch2pose.daz_bridge import DazBridgeClient
from sketch2pose.g9_rig import expand_hand_preset, get_rig_documentation, validate_and_clamp_pose
from sketch2pose.pose_estimator import estimate_pose_from_image
from sketch2pose.python_runner import PythonScriptRunner
import sketch2pose.server as s2p_server
from sketch2pose.server import Sketch2PoseService


def test_validate_and_clamp_pose() -> None:
    pose = {
        "r_upperarm": {"x": 0.0, "y": -20.0, "z": -200.0},  # G9 DSF z min is -90.0
        "head": {"x": 15.0, "y": -40.0, "z": 5.0},  # G9 DSF head.y min is -22.0
    }
    normalized, warnings = validate_and_clamp_pose(pose, clamp_limits=True)
    assert normalized["r_upperarm"]["z"] == -90.0
    assert normalized["head"]["y"] == -22.0
    assert len(warnings) == 2


def test_expand_hand_preset_mirrors_sides() -> None:
    left = expand_hand_preset("l", "open_spread")
    right = expand_hand_preset("r", "open_spread")
    assert "l_index1" in left
    assert "r_index1" in right
    assert left["l_index1"]["y"] == -right["r_index1"]["y"]

    l_fist = expand_hand_preset("l", "fist")
    r_fist = expand_hand_preset("r", "fist")
    # Genesis9.dsf: left fingers curl into palm on -Z, right fingers curl into palm on +Z
    assert l_fist["l_index2"]["z"] < -70.0
    assert r_fist["r_index2"]["z"] > 70.0
    assert l_fist["l_thumb2"]["y"] > 30.0
    assert r_fist["r_thumb2"]["y"] < -30.0


def test_rig_documentation_filters_groups() -> None:
    arms = get_rig_documentation(groups=["left_arm", "right_arm"])
    names = {b["bone"] for b in arms}
    assert {"l_upperarm", "l_forearm", "r_upperarm", "r_forearm"}.issubset(names)
    assert "head" not in names


def test_pose_estimator_handles_example_sketch() -> None:
    sketch = Path(__file__).resolve().parents[1] / "example_sketch_to_pose.jpeg"
    if not sketch.exists():
        return
    res = estimate_pose_from_image(str(sketch))
    assert res["width"] > 0
    assert res["height"] > 0


def test_bridge_ipc_roundtrip(tmp_path: Path) -> None:
    client = DazBridgeClient(bridge_dir=tmp_path, timeout_sec=3.0, http_url="http://127.0.0.1:1")
    client.ensure_dirs()

    def fake_daz_responder() -> None:
        deadline = time.monotonic() + 2.5
        while time.monotonic() < deadline:
            cmds = list(client.cmd_dir.glob("*.json"))
            if cmds:
                cmd_file = cmds[0]
                payload = json.loads(cmd_file.read_text(encoding="utf-8"))
                cmd_file.unlink()
                resp = {"ok": True, "id": payload["id"], "echo": payload["action"]}
                (client.resp_dir / cmd_file.name).write_text(json.dumps(resp), encoding="utf-8")
                return
            time.sleep(0.02)

    t = threading.Thread(target=fake_daz_responder, daemon=True)
    t.start()
    resp = client.send_command("ping")
    assert resp["ok"] is True
    assert resp["echo"] == "ping"


def test_python_runner_executes_inline_script() -> None:
    runner = PythonScriptRunner()
    res = runner.run(script="import os, sys\nprint(os.environ.get('DAZ_BRIDGE_HTTP_URL', ''))\nprint(21 * 2)")
    assert res["ok"] is True
    assert "http://127.0.0.1:18490" in res["stdout"]
    assert "42" in res["stdout"]


def test_annotate_sketch_keypoints_creates_image(tmp_path: Path) -> None:
    sketch = Path(__file__).resolve().parents[1] / "example_sketch_to_pose.jpeg"
    if not sketch.exists():
        return
    svc = Sketch2PoseService(bridge=DazBridgeClient(bridge_dir=tmp_path))
    out_png = tmp_path / "kp_test.png"
    res = svc.annotate_sketch_keypoints(
        sketch_path=str(sketch),
        keypoints={"head": [0.55, 0.34], "r_elbow": [0.73, 0.14], "r_wrist": [0.42, 0.16]},
        output_path=str(out_png),
    )
    assert out_png.exists()
    assert len(res) == 2
    assert res[1].type == "image"


def test_get_rig_reference_returns_presets_and_bones() -> None:
    ref = s2p_server.get_rig_reference(groups=["head_neck"])
    assert ref["ok"] is True
    assert "fist" in ref["hand_presets"]
    assert {b["bone"] for b in ref["bones"]} == {"neck1", "neck2", "head"}


def test_apply_pose_clamps_and_expands_hand_presets(tmp_path: Path) -> None:
    captured: dict = {}

    class _FakeBridge:
        def send_command(self, action: str, params: dict, timeout_sec: float = 10.0) -> dict:
            captured["action"] = action
            captured["params"] = params
            return {"ok": True, "figure": "Genesis9", "appliedBones": len(params.get("bone_rotations", {}))}

    old_bridge = s2p_server._service.bridge
    s2p_server._service.bridge = _FakeBridge()  # type: ignore[assignment]
    try:
        res = s2p_server.apply_pose(
            bone_rotations={"head": {"x": 5.0, "y": -50.0, "z": 0.0}},
            right_hand_preset="fist",
            reset_first=True,
        )
    finally:
        s2p_server._service.bridge = old_bridge

    assert res["ok"] is True
    assert captured["action"] == "apply_pose"
    rots = captured["params"]["bone_rotations"]
    assert rots["head"]["y"] == -22.0
    assert rots["r_index2"]["z"] > 70.0
    assert "warnings" in res


def test_camera_tools_forward_exact_rpc_payloads() -> None:
    calls: list = []

    class _FakeBridge:
        def send_command(self, action: str, params: dict, timeout_sec: float = 10.0) -> dict:
            calls.append((action, params))
            return {"ok": True}

    old_bridge = s2p_server._service.bridge
    s2p_server._service.bridge = _FakeBridge()  # type: ignore[assignment]
    try:
        assert s2p_server.set_camera_view(preset="face_closeup", yaw_deg=25.0)["ok"] is True
        assert s2p_server.navigate_camera(orbit_yaw_deg=-15.0, zoom_factor=1.5, focus_bone="head")["ok"] is True
        assert s2p_server.pose_limb_ik(limb="right_arm", relative_to="head", offset=[-10.0, 5.0, 15.0])["ok"] is True
    finally:
        s2p_server._service.bridge = old_bridge

    assert calls[0][0] == "set_camera_view"
    assert calls[0][1]["preset"] == "face_closeup"
    assert calls[0][1]["yaw_deg"] == 25.0
    assert calls[1][0] == "navigate_camera"
    assert calls[1][1]["orbit_yaw_deg"] == -15.0
    assert calls[1][1]["focus_bone"] == "head"
    assert calls[2][0] == "pose_limb_ik"
    assert calls[2][1]["relative_to"] == "head"


