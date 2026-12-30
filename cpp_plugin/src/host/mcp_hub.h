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

#pragma once

#include <functional>
#include <QMap>
#include <QObject>
#include <QStringList>
#include <QVector>

#include "host/agent_settings.h"
#include "host/mcp_stdio_client.h"

class PythonEnvManager;

/**
 * Open AI Host MCP Hub: manages arbitrary user-configured stdio MCP servers from mcp.json
 * plus the built-in host Python execution capability (run_python_script in the S2P AI Host venv).
 */
class McpHub : public QObject
{
    Q_OBJECT
public:
    explicit McpHub(PythonEnvManager* pythonEnv = nullptr, QObject* parent = nullptr);
    ~McpHub() override;

    QStringList reloadServers(const QVector<McpServerConfigEntry>& servers);
    void stopAll();

    QVector<McpToolInfo> allTools() const;
    void callExposedToolAsync(
        const QString& exposedName,
        const QJsonObject& arguments,
        std::function<void(const QJsonObject&)> callback
    );
    int activeServerCount() const;
    QString toolSummaryReport() const;
    QString diagnosticsReport() const;
    QString buildCapabilityRosterPrompt() const;
    bool hasServer(const QString& serverId) const;

private:
    void registerBuiltinHostTools();

    PythonEnvManager* m_pythonEnv = nullptr;
    QMap<QString, McpStdioClient*> m_clients;
    QMap<QString, McpToolInfo> m_toolMap;
};
