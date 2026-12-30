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

#include "host/mcp_stdio_client.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QProcessEnvironment>
#include <QTimer>

McpStdioClient::McpStdioClient(const McpServerConfigEntry& config, QObject* parent)
    : QObject(parent)
    , m_config(config)
{
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &McpStdioClient::onReadyReadStdout);
    connect(&m_process, &QProcess::readyReadStandardError, this, [this]() {
        m_stderrLog.append(QString::fromUtf8(m_process.readAllStandardError()));
        if (m_stderrLog.size() > 8000)
        {
            m_stderrLog = m_stderrLog.right(8000);
        }
    });
}

McpStdioClient::~McpStdioClient()
{
    m_process.disconnect(this);
    stop();
}

bool McpStdioClient::isRunning() const
{
    return m_process.state() == QProcess::Running;
}

void McpStdioClient::stop()
{
    m_pendingCallbacks.clear();
    if (m_process.state() != QProcess::NotRunning)
    {
        m_process.closeWriteChannel();
        m_process.kill();
        m_process.waitForFinished(300);
    }
}

bool McpStdioClient::startAndInitialize(QString* errorOut)
{
    stop();
    m_tools.clear();
    m_readBuffer.clear();
    m_stderrLog.clear();
    m_initializing = true;

    struct ScopeReset
    {
        bool& flag;
        ~ScopeReset() { flag = false; }
    } resetGuard{m_initializing};

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PYTHONUNBUFFERED", "1");
    for (auto it = m_config.env.begin(); it != m_config.env.end(); ++it)
    {
        env.insert(it.key(), it.value());
    }
    m_process.setProcessEnvironment(env);

    if (!m_config.workingDirectory.isEmpty())
    {
        m_process.setWorkingDirectory(m_config.workingDirectory);
    }

    m_process.start(m_config.command, m_config.args);
    if (!m_process.waitForStarted(5000))
    {
        if (errorOut)
        {
            *errorOut = QString("Failed to start MCP server '%1': %2").arg(m_config.id, m_process.errorString());
        }
        return false;
    }

    const QJsonObject initParams{
        {"protocolVersion", "2024-11-05"},
        {"capabilities", QJsonObject{}},
        {"clientInfo", QJsonObject{{"name", "sketch2pose-daz-host"}, {"version", "1.0.0"}}}
    };
    const QJsonObject initResp = sendRpcSync("initialize", initParams, 10000, true);
    if (initResp.contains("error") || !initResp.contains("result"))
    {
        if (errorOut)
        {
            *errorOut = QString("MCP initialize failed for '%1': %2")
                .arg(m_config.id, QString::fromUtf8(QJsonDocument(initResp).toJson(QJsonDocument::Compact)));
        }
        stop();
        return false;
    }

    sendRpcSync("notifications/initialized", QJsonObject(), 1000, false);

    const QJsonObject listResp = sendRpcSync("tools/list", QJsonObject(), 10000, true);
    const QJsonArray toolArr = listResp.value("result").toObject().value("tools").toArray();
    for (const QJsonValue& v : toolArr)
    {
        const QJsonObject t = v.toObject();
        McpToolInfo info;
        info.serverId = m_config.id;
        info.name = t.value("name").toString();
        info.exposedName = QString("%1__%2").arg(m_config.id, info.name);
        info.description = t.value("description").toString();
        info.inputSchema = t.value("inputSchema").toObject();
        m_tools.append(info);
    }
    return true;
}

void McpStdioClient::onReadyReadStdout()
{
    if (m_initializing)
    {
        return;
    }
    m_readBuffer.append(m_process.readAllStandardOutput());
    int nl = m_readBuffer.indexOf('\n');
    while (nl >= 0)
    {
        const QByteArray msgBytes = m_readBuffer.left(nl).trimmed();
        m_readBuffer.remove(0, nl + 1);
        if (!msgBytes.isEmpty())
        {
            const QJsonDocument doc = QJsonDocument::fromJson(msgBytes);
            if (doc.isObject())
            {
                const QJsonObject obj = doc.object();
                const int id = obj.value("id").toInt(-1);
                if (m_pendingCallbacks.contains(id))
                {
                    auto cb = m_pendingCallbacks.take(id);
                    if (cb)
                    {
                        cb(obj);
                    }
                }
            }
        }
        nl = m_readBuffer.indexOf('\n');
    }
}

void McpStdioClient::callToolAsync(
    const QString& toolName,
    const QJsonObject& arguments,
    std::function<void(const QJsonObject&)> callback,
    int timeoutMs)
{
    if (!isRunning())
    {
        if (callback)
        {
            callback(QJsonObject{{"error", QJsonObject{{"message", "MCP process is not running"}}}});
        }
        return;
    }

    const int id = m_nextId++;
    m_pendingCallbacks.insert(id, callback);

    const QJsonObject req{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"method", "tools/call"},
        {"params", QJsonObject{{"name", toolName}, {"arguments", arguments}}}
    };
    QByteArray line = QJsonDocument(req).toJson(QJsonDocument::Compact);
    line.append('\n');
    m_process.write(line);

    QPointer<McpStdioClient> self(this);
    QTimer::singleShot(timeoutMs, this, [self, id]() {
        if (!self)
        {
            return;
        }
        if (self->m_pendingCallbacks.contains(id))
        {
            auto cb = self->m_pendingCallbacks.take(id);
            if (cb)
            {
                cb(QJsonObject{{"error", QJsonObject{{"message", "Timeout waiting for MCP tool response"}}}});
            }
        }
    });
}

QJsonObject McpStdioClient::sendRpcSync(const QString& method, const QJsonObject& params, int timeoutMs, bool expectReply)
{
    if (!isRunning())
    {
        return QJsonObject{{"error", QJsonObject{{"message", "MCP process is not running"}}}};
    }

    const int id = m_nextId++;
    QJsonObject req{
        {"jsonrpc", "2.0"},
        {"method", method},
        {"params", params}
    };
    if (expectReply)
    {
        req["id"] = id;
    }

    QByteArray line = QJsonDocument(req).toJson(QJsonDocument::Compact);
    line.append('\n');
    m_process.write(line);
    m_process.waitForBytesWritten(2000);

    if (!expectReply)
    {
        return QJsonObject{{"ok", true}};
    }

    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs)
    {
        if (m_process.waitForReadyRead(100))
        {
            m_readBuffer.append(m_process.readAllStandardOutput());
        }
        int nl = m_readBuffer.indexOf('\n');
        while (nl >= 0)
        {
            const QByteArray msgBytes = m_readBuffer.left(nl).trimmed();
            m_readBuffer.remove(0, nl + 1);
            if (!msgBytes.isEmpty())
            {
                const QJsonDocument doc = QJsonDocument::fromJson(msgBytes);
                if (doc.isObject())
                {
                    const QJsonObject obj = doc.object();
                    if (obj.value("id").toInt(-1) == id)
                    {
                        return obj;
                    }
                }
            }
            nl = m_readBuffer.indexOf('\n');
        }
    }

    return QJsonObject{{"error", QJsonObject{{"message", QString("Timeout waiting for %1").arg(method)}}}};
}
