# Sketch2Pose AI Host — User Guide

Sketch2Pose AI Host adds a dockable AI workspace inside DAZ Studio 6. It does two things well: it turns any 2D sketch, reference photo, or spoken instruction into a clean character pose, and it lets you wire in any external MCP tools using standard `mcp.json` configuration.

---

## 1. Install & Turn On the Panel

Close DAZ Studio 6, run `Sketch2Pose_1.0.<build>.msi` (for example, `Sketch2Pose_1.0.3.msi`), and launch DAZ Studio 6 again.

Because DAZ Studio preserves your existing workspace layout, new plugin panels stay hidden until you enable them once. In the top menu, open **Window -> Panes (Tabs) -> Sketch2Pose AI Host** and dock the tab wherever you prefer on your screen.

---

## 2. Connect an AI Account

When the panel opens for the first time, a **Welcome & Quick Connect** card appears right inside the chat area. Consumer browser subscriptions like ChatGPT Plus or Google AI Ultra do not cover desktop plugin requests, so you will use a pay-as-you-go API account (or run locally for free with Ollama).

- **OpenRouter (Recommended):** Click **1-Click OpenRouter (Recommended)** and sign in with your Google, GitHub, or Facebook account (https://openrouter.ai/). Adding a \$5 prepaid balance at https://openrouter.ai/credits covers hundreds of poses across Gemini, Claude, GPT, and Meta Llama models, and your live `Used` and `Left` balance stays visible in the panel footer.
- **Google AI (Gemini):** Click **Google (Gemini)** for 1-click Google sign-in, or manage your key at https://aistudio.google.com/app/apikey.
- **OpenAI / ChatGPT:** Click **OpenAI** to sign in via browser, and verify billing at https://platform.openai.com/settings/organization/billing/overview.
- **Meta AI / GitHub:** Sign in via OpenRouter using Facebook or GitHub for one-click access, or manage direct developer credentials at https://llama.developer.meta.com/ and https://github.com/marketplace/models.
- **Local Ollama (Free & Offline):** Install Ollama (https://ollama.com/), pull a vision model such as `qwen2.5vl`, and click **Local Ollama**.

Offline voice dictation (**Dictate** or **F9**) is bundled with the installer and works immediately without an account or internet connection. If you ever want to paste a raw API key manually or adjust model routing, expand **Settings -> Accounts & Models -> Advanced: Manual API Keys & Routing...**.

---

## 3. Pose a Character (Sketch, Photo, or Voice)

You can work either from a 2D reference or directly by voice and text:

- **From a sketch or photo:** Click **+ File** (or paste from clipboard with `Ctrl+V`) and press **Enter**. The AI maps visible body, head, and finger landmarks, applies an initial 3D fit, and opens the split-screen **2D / 3D Pose Editor**. Adjust green 2D targets or arm depth cues (**Auto**, **Toward Cam**, **Away**) on the left and click **Apply Modified 2D Keypoints to 3D Pose**, or drag orange 3D control dots directly on the model on the right (fingertips tilt hands; toes tilt feet; **Cam:** buttons orbit, tilt, and zoom). Click **Accept and Set Pose** when satisfied. You can reopen your last session anytime via **Keypoints / Rot**.
- **By voice or text (no image needed):** Press **F9** (or click **Dictate**) and describe what you want—for example, *"Have her look slightly left, bend her right arm to wave, and zoom closer to her face."*

---

## 4. Extending with Extra MCP Tools (`mcp.json`)

Sketch2Pose AI Host uses the same `mcpServers` JSON format as Google Antigravity, Codex, Warp, and Cursor. Open **Settings -> MCP & Python**, paste any server entry inside `mcpServers`, and click **Apply mcp.json & Reload**:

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

External MCP clients can also connect to your running DAZ Studio 6 session at `http://127.0.0.1:18491/mcp`.
