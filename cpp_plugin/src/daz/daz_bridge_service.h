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

#include <atomic>
#include <QJsonObject>
#include <QObject>
#include <QString>

class DazHttpServer;
class DazSceneBridge;
class QProcess;

/**
 * Process-wide DAZ Studio Scene Bridge & HTTP RPC service (127.0.0.1:18490).
 * Decouples the DAZ Studio SDK RPC endpoint from both the AI Host UI pane
 * and external MCP servers (Sketch2Pose MCP, third-party DAZ MCPs, Python scripts).
 */
class DazBridgeService : public QObject
{
    Q_OBJECT
public:
    static DazBridgeService& instance();

    bool ensureStarted(quint16 port = 18490);
    void stop();
    bool isListening() const;
    quint16 port() const;

    DazSceneBridge* sceneBridge() const { return m_sceneBridge; }
    QJsonObject executeCommand(const QString& action, const QJsonObject& params);
    QString activeFigureLabel() const;

    void setInternalTurnActive(bool active) { m_internalTurnActive.store(active); }
    bool isInternalTurnActive() const { return m_internalTurnActive.load(); }
    void requestExternalPoseEditor(const QString& docPath);

signals:
    void poseWorkflowAccepted(const QString& docPath, const QJsonObject& doc);

private:
    explicit DazBridgeService(QObject* parent = nullptr);
    void startExternalHttpMcp(quint16 bridgePort);
    void stopExternalHttpMcp();

    DazSceneBridge* m_sceneBridge = nullptr;
    DazHttpServer* m_httpServer = nullptr;
    QProcess* m_externalMcpProcess = nullptr;
    void* m_externalMcpJob = nullptr;
    bool m_listening = false;
    std::atomic<bool> m_internalTurnActive{false};
};
