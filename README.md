# Sketch2Pose AI Host

An open-source AI workspace and **Sketch-to-Pose** plugin for **DAZ Studio 6**. Turn any 2D sketch or photo into a posed 3D character in seconds, bring your own AI account, and plug in additional tools using simple copy-and-paste **mcp.json** configuration—just like Google Antigravity, Codex, Warp, or Cursor.

> **Prefer a pre-built Windows installer?** A ready-to-run Windows x64 MSI installer (`Sketch2Pose`) is available on **[Gumroad](https://nathancrews.gumroad.com/l/kpscz)** (`https://nathancrews.gumroad.com/l/kpscz`).

![Sketch2Pose AI Host Workflow](docs/sketch2pose_demo.gif)

---

## Features

- **Sketch-to-Pose & Split-Screen 2D/3D Editor:** Paste any character sketch or photo (`Ctrl+V` or **+ File**), review green 2D landmarks and arm depth cues (`Toward Cam / Away`), refine orange 3D control dots directly on the model, orbit/tilt/zoom the camera, and finish with **Accept and Set Pose**.
- **Bring-Your-Own-Account AI (1-Click Sign-In):** Built-in browser sign-in for **OpenRouter (Recommended)**, **Google (Gemini)**, **OpenAI**, or free offline **Local Ollama**, with live OpenRouter `Used / Left` balance tracking right in the panel.
- **Simple Copy-and-Paste MCP Support (`mcp.json`):** Extend **Sketch2Pose AI Host** with any external MCP server using the same `mcp.json` format used by Google Antigravity, Codex, and Warp.
- **Bundled Offline Voice Dictation (`F9`):** Includes an offline local Whisper (`base.en`) speech-to-text helper out of the box.

---

## Extending with Custom MCPs (`mcp.json`)

Inside DAZ Studio 6, open **Settings -> MCP & Python** and paste any standard `mcpServers` block—just like configuring Antigravity, Codex, Warp, or Cursor—then click **Apply mcp.json & Reload**:

```json
{
  "mcpServers": {
    "filesystem": {
      "command": "npx",
      "args": ["-y", "@modelcontextprotocol/server-filesystem", "C:/MyDazProjects"]
    }
  }
}
```

External MCP clients (Antigravity, Claude Desktop, Cursor, etc.) can also connect directly to your running DAZ Studio 6 session via Streamable HTTP:

```json
{
  "mcpServers": {
    "sketch2pose": {
      "serverUrl": "http://127.0.0.1:18491/mcp"
    }
  }
}
```

---

## Developer Prerequisites (Windows x64)

- **Windows 10 / 11 (x64)**
- **DAZ Studio 6** and the **DAZ Studio 6 SDK** (e.g. `C:/Users/Public/Documents/My DAZ 3D Library/Daz Studio 6.26+ BETA SDK`)
- **Visual Studio 2022** (MSVC C++17 toolset)
- **CMake >= 3.22**
- **Qt 6.9.0 (`msvc2022_64`)** (matching DAZ Studio 6's Qt ABI)
- **Python >= 3.11**

---

## Building from Source

### 1. Build the C++ DAZ Studio 6 Plugin (`dsp_sketch2pose.dll`)

`CMakeLists.txt` reads the build number from [build.txt](build.txt) (`1.0.<build>`). Override `DAZ_SDK_DIR`, `DAZ_STUDIO_EXE_DIR`, or `Qt6_DIR` if your paths differ from [cpp_plugin/CMakeLists.txt](cpp_plugin/CMakeLists.txt):

```powershell
cmake -S cpp_plugin -B cpp_plugin/build -G "Visual Studio 17 2022" -A x64 `
  -DDAZ_SDK_DIR="C:/Users/Public/Documents/My DAZ 3D Library/Daz Studio 6.26+ BETA SDK" `
  -DDAZ_STUDIO_EXE_DIR="C:/Program Files/DAZ 3D/DAZStudio6" `
  -DQt6_DIR="D:/Qt6.8/6.9.0/msvc2022_64/lib/cmake/Qt6"

cmake --build cpp_plugin/build --config RelWithDebInfo
```

Copy `cpp_plugin/build/RelWithDebInfo/dsp_sketch2pose.dll` into your DAZ Studio 6 `plugins/` folder (for example, `C:\Program Files\DAZ 3D\DAZStudio6\plugins\`) and restart DAZ Studio 6. Turn on the panel via **Window -> Panes (Tabs) -> Sketch2Pose AI Host**.

### 2. Install the Python Package & Run Tests

```powershell
python -m venv .venv
.\.venv\Scripts\Activate.ps1
pip install -e ".[dev]"
pytest
```

Optional computer-vision extras (`mediapipe`, `numpy`):

```powershell
pip install -e ".[cv,dev]"
```

---

## Project Layout

- `cpp_plugin/src/daz/`: DAZ Studio 6 SDK RPC bridge, multi-anchor camera + 2D-to-3D DSON IK solver, viewport projection, and collision checks.
- `cpp_plugin/src/host/`: Settings, encrypted credential store, browser OAuth sign-in, Python environment manager, `mcp.json` hub, LLM streaming client, and voice dictation.
- `cpp_plugin/src/ui/`: Dockable **Sketch2Pose AI Host** pane, split-screen **KeypointEditorDialog**, and **AgentSettingsDialog**.
- `src/sketch2pose/`: Python posing service & rig utilities (`server.py`, `daz_bridge.py`, `g9_rig.py`, `pose_estimator.py`, `python_runner.py`).
- `scripts/`: Standalone Python environment (`Setup-PythonEnv.ps1` -> `%LOCALAPPDATA%\Sketch2Pose\python_env`) and offline Whisper dictation (`local_stt.py`).
- `daz_bridge/`: DAZ Script bridge helpers (`daz_mcp_bridge.dsa`).
- `tests/`: Python unit tests (`pytest`).
- `docs/`: Customer & technical documentation ([INSTALL_AND_SETUP_GUIDE.md](docs/INSTALL_AND_SETUP_GUIDE.md), [USER_GUIDE.md](docs/USER_GUIDE.md)).

---

## Contributing & License

Contributions, bug reports, and pull requests are welcome! Please run `pytest` before opening a PR.

- **Author & Copyright:** Copyright 2026 Nathan Crews (Original Author)
- **License:** Licensed under the [Apache License, Version 2.0](LICENSE).
