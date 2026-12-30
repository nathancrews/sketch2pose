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

"""Python IPC client for communicating with the DAZ Studio .dsa live bridge."""

from __future__ import annotations

import json
import os
import time
import urllib.error
import urllib.request
import uuid
from pathlib import Path
from typing import Any, Dict, Optional


class DazBridgeError(RuntimeError):
    """Raised when the DAZ Studio bridge is unavailable or returns an error."""


def get_default_bridge_dir() -> Path:
    """Resolve the IPC directory shared with daz_mcp_bridge.dsa."""
    override = os.environ.get("SKETCH2POSE_BRIDGE_DIR")
    if override:
        return Path(override)
    local_app_data = os.environ.get("LOCALAPPDATA")
    if local_app_data:
        return Path(local_app_data) / "Sketch2Pose"
    return Path.home() / ".sketch2pose"


class DazBridgeClient:
    """HTTP + file-queue IPC client for the DAZ Studio main-thread bridge."""

    _NO_PROXY_OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))

    def __init__(
        self,
        bridge_dir: Optional[Path] = None,
        timeout_sec: float = 10.0,
        http_url: Optional[str] = None,
    ) -> None:
        self.bridge_dir = Path(bridge_dir) if bridge_dir else get_default_bridge_dir()
        self.cmd_dir = self.bridge_dir / "commands"
        self.resp_dir = self.bridge_dir / "responses"
        self.status_file = self.bridge_dir / "bridge_status.json"
        self.timeout_sec = timeout_sec
        self.http_url = (
            http_url
            or os.environ.get("DAZ_BRIDGE_HTTP_URL")
            or os.environ.get("SKETCH2POSE_HTTP_URL", "http://127.0.0.1:18490")
        )

    def _try_http_health(self) -> Optional[Dict[str, Any]]:
        try:
            with self._NO_PROXY_OPENER.open(f"{self.http_url}/health", timeout=1.0) as resp:
                data = json.loads(resp.read().decode("utf-8"))
                if isinstance(data, dict) and data.get("ok"):
                    data["alive"] = True
                    return data
        except Exception:
            return None
        return None

    def _try_http_rpc(
        self,
        action: str,
        params: Optional[Dict[str, Any]],
        timeout_sec: float,
    ) -> Optional[Dict[str, Any]]:
        req = urllib.request.Request(
            f"{self.http_url}/rpc",
            data=json.dumps({"action": action, "params": params or {}}).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        try:
            with self._NO_PROXY_OPENER.open(req, timeout=timeout_sec) as resp:
                data = json.loads(resp.read().decode("utf-8"))
        except (urllib.error.URLError, TimeoutError, OSError):
            return None
        if not data.get("ok", False):
            raise DazBridgeError(data.get("error", f"DAZ command {action!r} failed"))
        return data

    def ensure_dirs(self) -> None:
        self.cmd_dir.mkdir(parents=True, exist_ok=True)
        self.resp_dir.mkdir(parents=True, exist_ok=True)

    def read_heartbeat(self) -> Dict[str, Any]:
        """Check native C++ HTTP bridge first, then fall back to .dsa file heartbeat."""
        http_health = self._try_http_health()
        if http_health is not None:
            return http_health
        if not self.status_file.exists():
            return {"alive": False, "reason": "Neither C++ HTTP bridge nor bridge_status.json found"}
        try:
            data = json.loads(self.status_file.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError) as exc:
            return {"alive": False, "reason": f"Failed to read heartbeat: {exc}"}

        ts_ms = data.get("timestampMs")
        if isinstance(ts_ms, (int, float)):
            age_sec = max(0.0, time.time() - (ts_ms / 1000.0))
            data["heartbeatAgeSec"] = round(age_sec, 2)
            if age_sec > 10.0:
                data["alive"] = False
                data["reason"] = f"Heartbeat stale ({age_sec:.1f}s old)"
        return data

    def send_command(
        self,
        action: str,
        params: Optional[Dict[str, Any]] = None,
        timeout_sec: Optional[float] = None,
    ) -> Dict[str, Any]:
        """Send a command to DAZ Studio (C++ HTTP bridge first, .dsa file-queue fallback)."""
        eff_timeout = timeout_sec or self.timeout_sec
        http_resp = self._try_http_rpc(action, params, eff_timeout)
        if http_resp is not None:
            return http_resp

        self.ensure_dirs()
        cmd_id = uuid.uuid4().hex
        payload = {
            "id": cmd_id,
            "action": action,
            "params": params or {},
        }
        tmp_path = self.cmd_dir / f"{cmd_id}.json.tmp"
        cmd_path = self.cmd_dir / f"{cmd_id}.json"
        resp_path = self.resp_dir / f"{cmd_id}.json"

        tmp_path.write_text(json.dumps(payload), encoding="utf-8")
        tmp_path.replace(cmd_path)

        deadline = time.monotonic() + (timeout_sec or self.timeout_sec)
        while time.monotonic() < deadline:
            if resp_path.exists():
                try:
                    raw = resp_path.read_text(encoding="utf-8")
                    resp = json.loads(raw)
                except (OSError, json.JSONDecodeError):
                    time.sleep(0.03)
                    continue
                finally:
                    try:
                        resp_path.unlink(missing_ok=True)
                    except OSError:
                        pass

                if not resp.get("ok", False):
                    raise DazBridgeError(resp.get("error", f"DAZ command {action!r} failed"))
                return resp
            time.sleep(0.04)

        try:
            cmd_path.unlink(missing_ok=True)
        except OSError:
            pass
        raise DazBridgeError(
            f"Timed out waiting for DAZ Studio bridge response to {action!r}. "
            "Ensure daz_mcp_bridge.dsa is running in DAZ Studio."
        )
