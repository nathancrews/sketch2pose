// Copyright 2026 Nathan Crews
// Original Author: Nathan Crews
// SPDX-License-Identifier: Apache-2.0
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "host/agent_settings.h"
#include "host/python_env_manager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>

namespace {

QJsonObject mapToJson(const QMap<QString, QString>& m)
{
    QJsonObject obj;
    for (auto it = m.begin(); it != m.end(); ++it)
    {
        obj[it.key()] = it.value();
    }
    return obj;
}

QMap<QString, QString> jsonToMap(const QJsonObject& obj)
{
    QMap<QString, QString> m;
    for (auto it = obj.begin(); it != obj.end(); ++it)
    {
        m[it.key()] = it.value().toString();
    }
    return m;
}

QString resolvePythonExe()
{
    const QString localPy = QDir::fromNativeSeparators(
        qEnvironmentVariable("LOCALAPPDATA") + "/Programs/Python/Python313/python.exe"
    );
    if (QFileInfo::exists(localPy))
    {
        return localPy;
    }
    return QStringLiteral("python");
}

QString upgradeLegacyGeminiModel(const QString& providerId, const QString& modelId)
{
    const QString p = providerId.toLower();
    const QString m = modelId.trimmed();
    if (p == "gemini" && (m.isEmpty() || m == "gemini-2.5-flash" || m == "gemini-2.0-flash" || m == "gemini-3.5-flash-lite"))
    {
        return QStringLiteral("gemini-3-flash-preview");
    }
    if (p == "openrouter" && (m.isEmpty() || m == "google/gemini-2.5-flash"))
    {
        return QStringLiteral("google/gemini-3-flash-preview");
    }
    return m;
}

} // namespace

QJsonObject ProviderEndpointConfig::toJson() const
{
    return QJsonObject{
        {"id", id},
        {"display_name", displayName},
        {"protocol", protocol},
        {"base_url", baseUrl},
        {"default_model", defaultModel},
        {"reasoning_model", reasoningModel},
        {"oauth_client_id", oauthClientId},
        {"oauth_client_secret", oauthClientSecret},
        {"custom_headers", mapToJson(customHeaders)}
    };
}

ProviderEndpointConfig ProviderEndpointConfig::fromJson(const QJsonObject& obj)
{
    ProviderEndpointConfig c;
    c.id = obj.value("id").toString();
    c.displayName = obj.value("display_name").toString(c.id);
    c.protocol = obj.value("protocol").toString("gemini");
    c.baseUrl = obj.value("base_url").toString();
    c.defaultModel = upgradeLegacyGeminiModel(c.id, obj.value("default_model").toString());
    c.reasoningModel = obj.value("reasoning_model").toString();
    c.oauthClientId = obj.value("oauth_client_id").toString();
    c.oauthClientSecret = obj.value("oauth_client_secret").toString();
    c.customHeaders = jsonToMap(obj.value("custom_headers").toObject());
    return c;
}

QJsonObject McpServerConfigEntry::toJson() const
{
    QJsonArray argArr;
    for (const QString& a : args)
    {
        argArr.append(a);
    }
    return QJsonObject{
        {"id", id},
        {"display_name", displayName},
        {"command", command},
        {"args", argArr},
        {"working_directory", workingDirectory},
        {"env", mapToJson(env)},
        {"enabled", enabled}
    };
}

McpServerConfigEntry McpServerConfigEntry::fromJson(const QJsonObject& obj)
{
    McpServerConfigEntry e;
    e.id = obj.value("id").toString();
    e.displayName = obj.value("display_name").toString(e.id);
    e.command = obj.value("command").toString();
    for (const QJsonValue& v : obj.value("args").toArray())
    {
        e.args.append(v.toString());
    }
    e.workingDirectory = obj.value("working_directory").toString();
    e.env = jsonToMap(obj.value("env").toObject());
    e.enabled = obj.value("enabled").toBool(true);
    return e;
}

const ProviderEndpointConfig* AgentSettings::findProvider(const QString& id) const
{
    for (const auto& p : providers)
    {
        if (p.id.compare(id, Qt::CaseInsensitive) == 0)
        {
            return &p;
        }
    }
    return providers.isEmpty() ? nullptr : &providers.first();
}

ProviderEndpointConfig* AgentSettings::findProviderMutable(const QString& id)
{
    for (auto& p : providers)
    {
        if (p.id.compare(id, Qt::CaseInsensitive) == 0)
        {
            return &p;
        }
    }
    return providers.isEmpty() ? nullptr : &providers.first();
}

QJsonObject AgentSettings::toMcpServersJson() const
{
    QJsonObject serversObj;
    for (const auto& m : mcpServers)
    {
        QJsonArray argArr;
        for (const QString& a : m.args)
        {
            argArr.append(a);
        }
        QJsonObject entry{
            {"command", m.command},
            {"args", argArr}
        };
        if (!m.workingDirectory.isEmpty())
        {
            entry["working_directory"] = m.workingDirectory;
        }
        if (!m.env.isEmpty())
        {
            entry["env"] = mapToJson(m.env);
        }
        if (!m.enabled)
        {
            entry["disabled"] = true;
        }
        if (!m.displayName.isEmpty() && m.displayName != m.id)
        {
            entry["display_name"] = m.displayName;
        }
        serversObj.insert(m.id, entry);
    }
    return QJsonObject{{"mcpServers", serversObj}};
}

bool AgentSettings::applyMcpServersJson(const QJsonObject& root, QString* errorOut)
{
    const QJsonObject serversObj = root.contains("mcpServers") && root.value("mcpServers").isObject()
        ? root.value("mcpServers").toObject()
        : root;

    if (serversObj.isEmpty())
    {
        if (errorOut)
        {
            *errorOut = "Expected a JSON object with \"mcpServers\": { \"server_name\": { \"command\": ... } }.";
        }
        return false;
    }

    QVector<McpServerConfigEntry> parsed;
    for (auto it = serversObj.begin(); it != serversObj.end(); ++it)
    {
        if (!it.value().isObject())
        {
            continue;
        }
        const QJsonObject obj = it.value().toObject();
        McpServerConfigEntry e;
        e.id = it.key().trimmed();
        e.displayName = obj.value("display_name").toString(e.id);
        e.command = obj.value("command").toString().trimmed();
        for (const QJsonValue& av : obj.value("args").toArray())
        {
            e.args.append(av.toString());
        }
        e.workingDirectory = obj.value("working_directory").toString(obj.value("cwd").toString()).trimmed();
        e.env = jsonToMap(obj.value("env").toObject());
        e.enabled = !obj.value("disabled").toBool(false) && obj.value("enabled").toBool(true);
        if (!e.id.isEmpty() && !e.command.isEmpty())
        {
            parsed.append(e);
        }
    }

    if (parsed.isEmpty())
    {
        if (errorOut)
        {
            *errorOut = "No valid MCP server entries (with \"command\") found in JSON.";
        }
        return false;
    }
    mcpServers = parsed;
    return true;
}

QJsonObject AgentSettings::toJson() const
{
    QJsonArray provArr;
    for (const auto& p : providers)
    {
        provArr.append(p.toJson());
    }
    QJsonArray mcpArr;
    for (const auto& m : mcpServers)
    {
        mcpArr.append(m.toJson());
    }
    return QJsonObject{
        {"active_provider", activeProvider},
        {"active_model", activeModel},
        {"auto_model_routing", autoModelRouting},
        {"auto_fast_model", autoFastModel},
        {"auto_reasoning_model", autoReasoningModel},
        {"stt_mode", sttMode},
        {"last_attachment_dir", lastAttachmentDir},
        {"system_prompt", systemPrompt},
        {"providers", provArr},
        {"mcp_servers", mcpArr}
    };
}

AgentSettings AgentSettings::fromJson(const QJsonObject& obj)
{
    AgentSettings s = createDefault();
    s.activeProvider = obj.value("active_provider").toString(s.activeProvider);
    s.activeModel = upgradeLegacyGeminiModel(s.activeProvider, obj.value("active_model").toString(s.activeModel));
    s.autoModelRouting = obj.value("auto_model_routing").toBool(s.autoModelRouting);
    s.autoFastModel = obj.value("auto_fast_model").toString(s.autoFastModel);
    s.autoReasoningModel = obj.value("auto_reasoning_model").toString(s.autoReasoningModel);
    s.sttMode = obj.value("stt_mode").toString(s.sttMode);
    s.lastAttachmentDir = obj.value("last_attachment_dir").toString(s.lastAttachmentDir);
    if (obj.contains("system_prompt") && !obj.value("system_prompt").toString().isEmpty())
    {
        const QString savedPrompt = obj.value("system_prompt").toString();
        if (!savedPrompt.contains("pose_figure_batch", Qt::CaseInsensitive))
        {
            s.systemPrompt = savedPrompt;
        }
    }

    if (obj.value("providers").isArray() && !obj.value("providers").toArray().isEmpty())
    {
        s.providers.clear();
        for (const QJsonValue& v : obj.value("providers").toArray())
        {
            s.providers.append(ProviderEndpointConfig::fromJson(v.toObject()));
        }
    }
    if (obj.value("mcp_servers").isArray() && !obj.value("mcp_servers").toArray().isEmpty())
    {
        s.mcpServers.clear();
        for (const QJsonValue& v : obj.value("mcp_servers").toArray())
        {
            s.mcpServers.append(McpServerConfigEntry::fromJson(v.toObject()));
        }
    }
    return s;
}

AgentSettings AgentSettings::createDefault()
{
    AgentSettings s;
    s.activeProvider = "gemini";
    s.activeModel = "gemini-3-flash-preview";
    s.systemPrompt =
        "You are the Sketch2Pose AI Host assistant inside DAZ Studio 6. "
        "Communicate concisely and clearly without emojis. "
        "You can invoke any connected MCP server tools configured in mcp.json as well as `run_python_script`. "
        "When posing a figure from an attached 2D sketch or photo via `sketch2pose`:\n"
        "1. If `[Active Scene Context]` shows `Active Figures: NONE`, load one ONCE via `sketch2pose__list_content_models` + `sketch2pose__select_or_load_model`.\n"
        "2. Inspect the gridded image carefully and call `sketch2pose__annotate_sketch_keypoints` ONCE with all visible landmarks, `framing`, `pose_intent`, `depth_hints`, and initial camera `yaw_deg`/`pitch_deg`.\n"
        "3. Stop immediately after calling `annotate_sketch_keypoints` — the host runs the initial 3D fit automatically and opens the Unified 2D/3D Pose Editor for the user.\n"
        "When posing or adjusting a figure or camera from text or voice dictation without an image:\n"
        "- Call `sketch2pose__get_pose_state` / `sketch2pose__get_rig_reference` to inspect current joints, then use `sketch2pose__apply_pose`, `sketch2pose__pose_limb_ik`, `sketch2pose__set_camera_view`, or `sketch2pose__navigate_camera` (or `sketch2pose__run_daz_script` for lights, props, expressions, or materials).";

    s.providers.append(ProviderEndpointConfig{
        "gemini",
        "Google Gemini (Default)",
        "gemini",
        "https://generativelanguage.googleapis.com/v1beta",
        "gemini-3-flash-preview",
        "gemini-3.1-pro-preview",
        QString(),
        QString(),
        {}
    });
    s.providers.append(ProviderEndpointConfig{
        "openrouter",
        "OpenRouter SSO (Google / Facebook / GitHub)",
        "openai_compatible",
        "https://openrouter.ai/api/v1",
        "google/gemini-3-flash-preview",
        "google/gemini-3.1-pro-preview",
        QString(),
        QString(),
        {}
    });
    s.providers.append(ProviderEndpointConfig{
        "openai",
        "OpenAI / ChatGPT",
        "openai_compatible",
        "https://api.openai.com/v1",
        "gpt-4.1-mini",
        "gpt-4.1",
        QString(),
        QString(),
        {}
    });
    s.providers.append(ProviderEndpointConfig{
        "anthropic",
        "Anthropic Claude",
        "anthropic",
        "https://api.anthropic.com/v1",
        "claude-sonnet-4-20250514",
        "claude-sonnet-4-20250514",
        QString(),
        QString(),
        {}
    });
    s.providers.append(ProviderEndpointConfig{
        "meta",
        "Meta Llama API",
        "openai_compatible",
        "https://api.llama.com/compat/v1",
        "Llama-4-Maverick-17B-128E-Instruct-FP8",
        "Llama-4-Maverick-17B-128E-Instruct-FP8",
        QString(),
        QString(),
        {}
    });
    s.providers.append(ProviderEndpointConfig{
        "custom",
        "Custom OpenAI / Local Ollama",
        "openai_compatible",
        "http://localhost:11434/v1",
        "qwen2.5vl",
        "qwen2.5vl",
        QString(),
        QString(),
        {}
    });

    const QString bundledExe = QStringLiteral("C:/Program Files/Sketch2Pose/sketch2pose-mcp.exe");
    const QString installedPkgDir = QStringLiteral("C:/Program Files/Sketch2Pose");
    const QString appDataDir = AgentSettingsStore::settingsDirPath();
    const QString devPkgDir = QStringLiteral("d:/Projects/sketch2pose");

    if (PythonEnvManager::isManagedVenvReady() && QDir(installedPkgDir + "/mcp_src/sketch2pose").exists())
    {
        s.mcpServers.append(McpServerConfigEntry{
            "sketch2pose",
            "Sketch2Pose MCP Service",
            PythonEnvManager::hostVenvPython(),
            QStringList{"-m", "sketch2pose.server"},
            appDataDir,
            {{"DAZ_BRIDGE_HTTP_URL", "http://127.0.0.1:18490"}, {"PYTHONPATH", installedPkgDir + "/mcp_src"}},
            true
        });
    }
    else if (QFileInfo::exists(bundledExe))
    {
        s.mcpServers.append(McpServerConfigEntry{
            "sketch2pose",
            "Sketch2Pose MCP Service",
            bundledExe,
            QStringList{},
            appDataDir,
            {{"DAZ_BRIDGE_HTTP_URL", "http://127.0.0.1:18490"}},
            true
        });
    }
    else if (PythonEnvManager::isManagedVenvReady() && QDir(devPkgDir + "/src/sketch2pose").exists())
    {
        s.mcpServers.append(McpServerConfigEntry{
            "sketch2pose",
            "Sketch2Pose MCP Service",
            PythonEnvManager::hostVenvPython(),
            QStringList{"-m", "sketch2pose.server"},
            devPkgDir,
            {{"DAZ_BRIDGE_HTTP_URL", "http://127.0.0.1:18490"}, {"PYTHONPATH", devPkgDir + "/src"}},
            true
        });
    }
    else
    {
        s.mcpServers.append(McpServerConfigEntry{
            "sketch2pose",
            "Sketch2Pose MCP Service",
            PythonEnvManager::resolvePythonExecutable(),
            QStringList{"-m", "sketch2pose.server"},
            appDataDir,
            {{"DAZ_BRIDGE_HTTP_URL", "http://127.0.0.1:18490"}, {"PYTHONPATH", installedPkgDir + "/mcp_src"}},
            true
        });
    }

    return s;
}

QString AgentSettingsStore::settingsDirPath()
{
    const QString localAppData = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString newDir = QDir(localAppData).filePath("Sketch2Pose");
    const QStringList legacyDirs{
        QDir(localAppData).filePath("daz_ai_host"),
        QDir(localAppData).filePath("sketch2pose_host")
    };

    if (!QDir(newDir).exists())
    {
        QDir().mkpath(newDir);
    }
    for (const QString& legacyDir : legacyDirs)
    {
        if (!QDir(legacyDir).exists())
        {
            continue;
        }
        for (const QString& fname : QStringList{"settings.json", "mcp.json", "agent_credentials.bin"})
        {
            const QString src = QDir(legacyDir).filePath(fname);
            const QString dst = QDir(newDir).filePath(fname);
            if (QFileInfo::exists(src) && !QFileInfo::exists(dst))
            {
                QFile::copy(src, dst);
            }
        }
    }
    return newDir;
}

QString AgentSettingsStore::settingsFilePath()
{
    return QDir(settingsDirPath()).filePath("settings.json");
}

QString AgentSettingsStore::mcpJsonFilePath()
{
    return QDir(settingsDirPath()).filePath("mcp.json");
}

AgentSettings AgentSettingsStore::load()
{
    QFile file(settingsFilePath());
    if (!file.exists() || !file.open(QIODevice::ReadOnly))
    {
        AgentSettings seeded = AgentSettings::createDefault();
        save(seeded);
        return seeded;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
    {
        return AgentSettings::createDefault();
    }
    AgentSettings loaded = AgentSettings::fromJson(doc.object());
    bool needsSave = false;

    // Remove legacy providers from older settings files if present
    for (int i = loaded.providers.size() - 1; i >= 0; --i)
    {
        if (loaded.providers[i].id.compare("atlasai_cloud", Qt::CaseInsensitive) == 0)
        {
            loaded.providers.removeAt(i);
            needsSave = true;
        }
    }
    if (loaded.activeProvider.compare("atlasai_cloud", Qt::CaseInsensitive) == 0)
    {
        loaded.activeProvider = QStringLiteral("openrouter");
        loaded.activeModel = QStringLiteral("google/gemini-3-flash-preview");
        needsSave = true;
    }

    // Upgrade legacy settings: ensure sketch2pose points to the managed S2P Python environment if available.
    if (loaded.autoReasoningModel == QStringLiteral("google/gemini-3.8-flash"))
    {
        loaded.autoModelRouting = false;
        loaded.autoReasoningModel = QStringLiteral("google/gemini-3.5-flash-lite");
        needsSave = true;
    }
    if (PythonEnvManager::isManagedVenvReady())
    {
        for (auto& m : loaded.mcpServers)
        {
            if (m.id == QStringLiteral("sketch2pose") &&
                (m.command.contains(QStringLiteral("Python313"), Qt::CaseInsensitive) ||
                 m.command.contains(QStringLiteral("daz_ai_host"), Qt::CaseInsensitive)))
            {
                m.command = PythonEnvManager::hostVenvPython();
                m.env.insert(QStringLiteral("DAZ_BRIDGE_HTTP_URL"), QStringLiteral("http://127.0.0.1:18490"));
                needsSave = true;
            }
        }
    }
    if (needsSave)
    {
        save(loaded);
    }
    return loaded;
}

bool AgentSettingsStore::save(const AgentSettings& settings)
{
    QDir().mkpath(settingsDirPath());
    QFile file(settingsFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return false;
    }
    file.write(QJsonDocument(settings.toJson()).toJson(QJsonDocument::Indented));

    QFile mcpFile(mcpJsonFilePath());
    if (mcpFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        mcpFile.write(QJsonDocument(settings.toMcpServersJson()).toJson(QJsonDocument::Indented));
    }
    return true;
}
