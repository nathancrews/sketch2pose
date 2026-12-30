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
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QProcess>
#include <QVector>

#include "host/agent_settings.h"

struct McpToolInfo
{
    QString serverId;
    QString name;
    QString exposedName;
    QString description;
    QJsonObject inputSchema;
};

/**
 * JSON-RPC 2.0 stdio client for a single MCP server process.
 * Supports non-blocking async tool calls so DAZ Studio's main GUI thread
 * (and DazHttpServer) never deadlocks or freezes.
 */
class McpStdioClient : public QObject
{
    Q_OBJECT
public:
    explicit McpStdioClient(const McpServerConfigEntry& config, QObject* parent = nullptr);
    ~McpStdioClient() override;

    bool startAndInitialize(QString* errorOut = nullptr);
    void stop();
    bool isRunning() const;

    const McpServerConfigEntry& config() const { return m_config; }
    const QVector<McpToolInfo>& tools() const { return m_tools; }
    const QString& stderrLog() const { return m_stderrLog; }

    void callToolAsync(
        const QString& toolName,
        const QJsonObject& arguments,
        std::function<void(const QJsonObject&)> callback,
        int timeoutMs = 90000
    );

private slots:
    void onReadyReadStdout();

private:
    QJsonObject sendRpcSync(const QString& method, const QJsonObject& params, int timeoutMs, bool expectReply = true);

    McpServerConfigEntry m_config;
    QProcess m_process;
    QByteArray m_readBuffer;
    QString m_stderrLog;
    bool m_initializing = false;
    int m_nextId = 1;
    QVector<McpToolInfo> m_tools;
    QMap<int, std::function<void(const QJsonObject&)>> m_pendingCallbacks;
};
