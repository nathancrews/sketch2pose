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

#include "host/mcp_hub.h"

#include "host/python_env_manager.h"

McpHub::McpHub(PythonEnvManager* pythonEnv, QObject* parent)
    : QObject(parent)
    , m_pythonEnv(pythonEnv)
{
    registerBuiltinHostTools();
}

McpHub::~McpHub()
{
    stopAll();
}

void McpHub::registerBuiltinHostTools()
{
    if (!m_pythonEnv)
    {
        return;
    }

    McpToolInfo pyTool;
    pyTool.serverId = QStringLiteral("host_python");
    pyTool.name = QStringLiteral("run_python_script");
    pyTool.exposedName = QStringLiteral("run_python_script");
    pyTool.description = QStringLiteral(
        "Execute a Python 3 script in the managed S2P AI Host Python environment (outside DAZ Studio) "
        "for local file processing, mesh conversions, or math. Do NOT use this to query, load, or pose "
        "DAZ Studio figures when `sketch2pose__*` or `run_daz_script` MCP tools are available."
    );
    pyTool.inputSchema = PythonEnvManager::runPythonToolSchema();
    m_toolMap.insert(pyTool.exposedName, pyTool);
}

void McpHub::stopAll()
{
    for (McpStdioClient* client : m_clients)
    {
        if (client)
        {
            client->stop();
            client->deleteLater();
        }
    }
    m_clients.clear();
    m_toolMap.clear();
}

QStringList McpHub::reloadServers(const QVector<McpServerConfigEntry>& servers)
{
    stopAll();
    registerBuiltinHostTools();

    QStringList errors;
    for (const McpServerConfigEntry& cfg : servers)
    {
        if (!cfg.enabled || cfg.id.isEmpty() || cfg.command.isEmpty())
        {
            continue;
        }
        auto* client = new McpStdioClient(cfg, this);
        QString err;
        if (client->startAndInitialize(&err))
        {
            m_clients.insert(cfg.id, client);
            for (const McpToolInfo& tool : client->tools())
            {
                if (m_pythonEnv && tool.name == QStringLiteral("run_python_script"))
                {
                    continue;
                }
                m_toolMap.insert(tool.exposedName, tool);
            }
        }
        else
        {
            errors.append(err);
            client->deleteLater();
        }
    }
    return errors;
}

QVector<McpToolInfo> McpHub::allTools() const
{
    QVector<McpToolInfo> out;
    out.reserve(m_toolMap.size());
    for (const auto& t : m_toolMap)
    {
        out.append(t);
    }
    return out;
}

void McpHub::callExposedToolAsync(
    const QString& exposedName,
    const QJsonObject& arguments,
    std::function<void(const QJsonObject&)> callback)
{
    if (exposedName == QStringLiteral("run_python_script") && m_pythonEnv)
    {
        m_pythonEnv->runScriptAsync(
            arguments.value("script").toString(),
            arguments.value("script_path").toString(),
            arguments.value("working_dir").toString(),
            arguments.value("timeout_sec").toInt(120),
            callback
        );
        return;
    }

    if (!m_toolMap.contains(exposedName))
    {
        if (callback)
        {
            callback(QJsonObject{{"error", QString("Unknown MCP tool: %1").arg(exposedName)}});
        }
        return;
    }
    const McpToolInfo info = m_toolMap.value(exposedName);
    McpStdioClient* client = m_clients.value(info.serverId, nullptr);
    if (!client)
    {
        if (callback)
        {
            callback(QJsonObject{{"error", QString("MCP server '%1' is not running").arg(info.serverId)}});
        }
        return;
    }
    client->callToolAsync(info.name, arguments, callback);
}

int McpHub::activeServerCount() const
{
    return m_clients.size();
}

bool McpHub::hasServer(const QString& serverId) const
{
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it)
    {
        if (it.key().compare(serverId, Qt::CaseInsensitive) == 0 && it.value() && it.value()->isRunning())
        {
            return true;
        }
    }
    return false;
}

QString McpHub::buildCapabilityRosterPrompt() const
{
    QStringList lines;
    lines.append(QStringLiteral("[Connected MCP Servers & Host Capabilities]"));
    lines.append(QStringLiteral(
        "You are an Open AI Host running inside DAZ Studio 6. Below are ALL currently active MCP servers "
        "and built-in tools. Whenever a user's request matches a connected MCP server's domain, prefer that "
        "MCP server's specialized tools rather than writing ad-hoc Python scripts."
    ));

    for (auto it = m_clients.begin(); it != m_clients.end(); ++it)
    {
        McpStdioClient* c = it.value();
        if (!c || !c->isRunning())
        {
            continue;
        }

        const auto tools = c->tools();
        QStringList exposedNames;
        for (const McpToolInfo& t : tools)
        {
            if (m_pythonEnv && t.name == QStringLiteral("run_python_script"))
            {
                continue;
            }
            exposedNames.append(t.exposedName);
        }

        const QString sampleList = exposedNames.size() <= 16
            ? exposedNames.join(QStringLiteral(", "))
            : (exposedNames.mid(0, 14).join(QStringLiteral(", ")) + QString(" ... (+%1 more)").arg(exposedNames.size() - 14));

        lines.append(
            QString("- `%1` (%2, %3 tools): %4")
                .arg(it.key(), c->config().displayName)
                .arg(exposedNames.size())
                .arg(sampleList)
        );
    }

    if (m_pythonEnv)
    {
        lines.append(
            QString("- `host_python` (Built-in Managed S2P AI Host Python Environment): `run_python_script` "
                    "(use ONLY for local file/data/mesh processing outside DAZ Studio when no specialized MCP tool applies).")
        );
    }

    return lines.join(QStringLiteral("\n"));
}

QString McpHub::toolSummaryReport() const
{
    QStringList blocks;
    if (m_pythonEnv)
    {
        blocks.append(
            QString("=== Built-in Host Python Runner (host_python) - 1 tool ===\n"
                    "  - run_python_script: Execute Python 3 scripts in %1")
                .arg(PythonEnvManager::resolvePythonExecutable())
        );
    }

    if (m_clients.isEmpty())
    {
        blocks.append(QStringLiteral("No external stdio MCP servers running.\nClick 'Apply mcp.json & Reload' to start configured servers."));
        return blocks.join("\n\n");
    }

    for (auto it = m_clients.begin(); it != m_clients.end(); ++it)
    {
        McpStdioClient* c = it.value();
        if (!c)
        {
            continue;
        }
        const auto tools = c->tools();
        QStringList itemLines;
        itemLines.append(
            QString("=== %1 (%2) - %3 tool(s) ===")
                .arg(c->config().displayName, it.key())
                .arg(tools.size())
        );
        for (const McpToolInfo& t : tools)
        {
            const QString firstLine = t.description.section('\n', 0, 0).trimmed();
            const QString shortDesc = firstLine.size() > 90 ? (firstLine.left(87) + "...") : firstLine;
            itemLines.append(QString("  - %1: %2").arg(t.name, shortDesc));
        }
        blocks.append(itemLines.join("\n"));
    }
    return blocks.join("\n\n");
}

QString McpHub::diagnosticsReport() const
{
    QStringList lines;
    lines.append(QString("Python Environment: %1").arg(PythonEnvManager::statusSummary()));
    lines.append(QString("Active Stdio MCP Servers: %1 | Total Exposed Tools: %2").arg(m_clients.size()).arg(m_toolMap.size()));
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it)
    {
        McpStdioClient* c = it.value();
        if (!c)
        {
            continue;
        }
        lines.append(
            QString("\n[%1] %2 - Running: %3 | Tools: %4")
                .arg(it.key(), c->config().displayName, c->isRunning() ? "YES" : "NO")
                .arg(c->tools().size())
        );
        if (!c->stderrLog().trimmed().isEmpty())
        {
            lines.append("  Stderr:\n" + c->stderrLog().trimmed());
        }
    }
    if (m_clients.isEmpty())
    {
        lines.append("\nNo stdio MCP servers are currently running. Check Command/Args in mcp.json.");
    }
    return lines.join("\n");
}
