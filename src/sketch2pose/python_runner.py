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

"""Managed S2P AI Host Python environment script runner."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any, Dict, Optional


class PythonScriptRunner:
    """Resolves the shared S2P AI Host Python virtual environment and executes Python scripts safely."""

    def __init__(self, default_bridge_url: str = "http://127.0.0.1:18490") -> None:
        self._default_bridge_url = default_bridge_url

    @staticmethod
    def resolve_python_executable() -> Optional[str]:
        install_dir = os.environ.get("SKETCH2POSE_INSTALL_DIR", "").strip()
        if install_dir:
            bundled = Path(install_dir) / "python" / "python.exe"
            if bundled.is_file():
                return str(bundled)

        default_bundled = Path(r"C:\Program Files\Pelogic\Sketch2Pose\python\python.exe")
        if default_bundled.is_file():
            return str(default_bundled)

        local_appdata = os.environ.get("LOCALAPPDATA", "")
        if local_appdata:
            host_py = Path(local_appdata) / "Sketch2Pose" / "python_env" / "Scripts" / "python.exe"
            if host_py.is_file():
                return str(host_py)

        # Never fall back to sys.executable when running inside a frozen PyInstaller bundle.
        if not getattr(sys, "frozen", False) and sys.executable and Path(sys.executable).is_file():
            return sys.executable

        if local_appdata:
            programs_py = Path(local_appdata) / "Programs" / "Python"
            if programs_py.is_dir():
                candidates = sorted(programs_py.rglob("python.exe"), reverse=True)
                for candidate in candidates:
                    return str(candidate)

        found = shutil.which("python")
        if found and "WindowsApps" not in found:
            return found
        return None

    def run(
        self,
        script: Optional[str] = None,
        script_path: Optional[str] = None,
        working_dir: Optional[str] = None,
        timeout_sec: int = 120,
    ) -> Dict[str, Any]:
        if not script and not script_path:
            return {"ok": False, "error": "Provide either 'script' or 'script_path'."}

        py_exec = self.resolve_python_executable()
        if not py_exec:
            return {
                "ok": False,
                "error": "No Python 3 environment found. Run Setup-PythonEnv.ps1 or click 'Setup Python Env' in DAZ AI Host Settings.",
            }

        temp_file: Optional[str] = None
        target_path = script_path or ""
        try:
            if script:
                fd, temp_file = tempfile.mkstemp(prefix="daz_ai_py_", suffix=".py")
                with os.fdopen(fd, "w", encoding="utf-8") as handle:
                    handle.write(script)
                target_path = temp_file
            elif not os.path.isfile(target_path):
                return {"ok": False, "error": f"script_path not found: {target_path}"}

            cwd = working_dir if (working_dir and os.path.isdir(working_dir)) else None
            env = dict(os.environ)
            env.setdefault("DAZ_BRIDGE_HTTP_URL", self._default_bridge_url)
            env.setdefault("SKETCH2POSE_HTTP_URL", self._default_bridge_url)

            clamped_timeout = max(1, min(300, int(timeout_sec)))
            t0 = time.perf_counter()
            proc = subprocess.run(
                [py_exec, target_path],
                cwd=cwd,
                env=env,
                capture_output=True,
                text=True,
                stdin=subprocess.DEVNULL,
                timeout=clamped_timeout,
            )
            elapsed_ms = round((time.perf_counter() - t0) * 1000.0, 1)
            return {
                "ok": proc.returncode == 0,
                "python_executable": py_exec,
                "exit_code": proc.returncode,
                "elapsed_ms": elapsed_ms,
                "stdout": proc.stdout[-16000:] if proc.stdout else "",
                "stderr": proc.stderr[-8000:] if proc.stderr else "",
            }
        except subprocess.TimeoutExpired:
            return {"ok": False, "error": f"Python script timed out after {timeout_sec}s."}
        except Exception as exc:
            return {"ok": False, "error": str(exc)}
        finally:
            if temp_file and os.path.isfile(temp_file):
                try:
                    os.remove(temp_file)
                except OSError:
                    pass
