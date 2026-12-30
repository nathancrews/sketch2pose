# Sketch2Pose AI Host — Install & Setup Guide

Sketch2Pose AI Host adds a dockable AI workspace inside DAZ Studio 6 (Windows 10/11 64-bit). In two minutes, you can install the plugin, connect an AI account in one click, and pose characters from any 2D sketch, photo, or spoken instruction. Offline voice dictation (**Dictate** / **F9**) is built into the installer and works immediately without an account.

---

## 1. Install & Enable the Panel

1. Close **DAZ Studio 6** if it is running, then run `Sketch2Pose_1.0.3.msi` and follow the setup wizard.

> **[Screenshot Placeholder — Installer Wizard]**  
> *Insert screenshot of the Sketch2Pose 1.0.3 Setup screen (`docs/images/01_installer.png`).*

2. Launch **DAZ Studio 6** and load a character (for example, Genesis 9). Because DAZ Studio keeps your existing workspace layout, new plugin panels remain hidden until you turn them on once via **Window -> Panes (Tabs) -> Sketch2Pose AI Host**, then dock the tab wherever you like.

> **[Screenshot Placeholder — Turning On the Pane in DAZ Studio 6]**  
> *Insert screenshot showing Window -> Panes (Tabs) -> Sketch2Pose AI Host checked and docked (`docs/images/02_open_pane.png`).*

---

## 2. Connect Your AI Account (First-Time Setup)

The first time you open **Sketch2Pose AI Host**, a **Welcome & Quick Connect** card appears inside the panel. Note that consumer web subscriptions (ChatGPT Plus, Google AI Ultra, Claude Pro) do not cover desktop plugin requests, so you will connect a pay-as-you-go API account or run locally with Ollama.

> **[Screenshot Placeholder — First-Run Welcome & Quick Connect Card]**  
> *Insert screenshot of the Welcome card showing the 1-click sign-in buttons and portal links (`docs/images/03_welcome_card.png`).*

- **OpenRouter (Recommended):** Click **1-Click OpenRouter (Recommended)** and sign in with your existing **Google**, **GitHub**, or **Facebook** account (https://openrouter.ai/). Adding a \$5 prepaid credit at https://openrouter.ai/credits covers hundreds of poses across Gemini, Claude, GPT, and Meta Llama models, and shows your live `Used` and `Left` balance right in the panel.
- **Google AI (Gemini):** Click **Google (Gemini)** to sign in with Google, or check your account at https://aistudio.google.com/app/apikey.
- **OpenAI / ChatGPT:** Verify billing at https://platform.openai.com/settings/organization/billing/overview, then click **OpenAI** to sign in via your browser.
- **Facebook / Meta AI & GitHub:** Use **OpenRouter** above for one-click sign-in with Facebook or GitHub, or manage direct developer credentials at https://llama.developer.meta.com/ and https://github.com/marketplace/models.
- **Local Ollama (Free & Offline):** Install Ollama from https://ollama.com/, pull a vision model (such as `qwen2.5vl`), and click **Local Ollama**.

> **[Screenshot Placeholder — OpenRouter Browser Sign-In & Credits Page]**  
> *Insert screenshot of the OpenRouter approval / credits screen (`docs/images/04_openrouter_setup.png`).*

---

## 3. Settings & Extra MCP Tools (`Settings`)

Click **Settings** in the top-right corner of the panel whenever you want to switch models, check your spend, or add extra tools:

- **Accounts & Models:** Reconnect an account, switch your **Default Model** (vision-capable models are tagged `[BEST VISION]`), or click **Test Active Connection**. Raw API key entry and custom model routing stay tucked inside **Advanced: Manual API Keys & Routing...** so normal setups stay uncluttered.

> **[Screenshot Placeholder — Settings: Accounts & Models]**  
> *Insert screenshot of the Accounts & Models tab (`docs/images/05_settings_accounts.png`).*

> **[Screenshot Placeholder — Settings: Advanced Manual API Keys Drawer]**  
> *Insert screenshot with Advanced: Manual API Keys & Routing... expanded (`docs/images/06_settings_advanced.png`).*

- **MCP & Python:** Leave the defaults untouched for normal posing. To give the AI additional tools (using the same copy-and-paste `mcpServers` JSON format as Google Antigravity, Codex, Warp, or Cursor), paste your configuration and click **Apply mcp.json & Reload**:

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

> **[Screenshot Placeholder — Settings: MCP & Python]**  
> *Insert screenshot of the MCP & Python tab (`docs/images/07_settings_addons.png`).*

---

## 4. Your First Pose in 60 Seconds

Attach a sketch or photo with **+ File** (or `Ctrl+V`) and press **Enter**—or press **F9** (**Dictate**) with no image and describe the pose out loud. Sketch2Pose runs an initial 3D fit and opens the split-screen **2D / 3D Pose Editor**: adjust green 2D landmarks or arm depth cues (**Auto**, **Toward Cam**, **Away**) on the left and click **Apply Modified 2D Keypoints to 3D Pose**, or drag orange 3D control dots directly on the model on the right (fingertips tilt hands, toes tilt feet, and **Cam:** buttons orbit, tilt, and zoom). Click **Accept and Set Pose** when done, or reopen your last session anytime via **Keypoints / Rot**.

![2D/3D Split-Screen Pose Editor](sketch2pose1.JPG)
*Split-screen 2D/3D Pose Editor: 2D targets on the left, live draggable 3D joints on the right.*

![Final Posed Character in DAZ Studio 6](sketch2pose3D.JPG)
*Final posed Genesis 9 character inside DAZ Studio 6 alongside Sketch2Pose AI Host.*
