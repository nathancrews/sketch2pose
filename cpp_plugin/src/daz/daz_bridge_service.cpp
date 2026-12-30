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

#include "daz/daz_bridge_service.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include "daz/daz_http_server.h"
#include "daz/daz_scene_bridge.h"
#include "host/python_env_manager.h"
#include "ui/keypoint_editor_dialog.h"

DazBridgeService::DazBridgeService(QObject* parent)
    : QObject(parent)
{
    m_sceneBridge = new DazSceneBridge(this);
    m_httpServer = new DazHttpServer(m_sceneBridge, this);
}

DazBridgeService& DazBridgeService::instance()
{
    static DazBridgeService* s_instance = nullptr;
    if (!s_instance)
    {
        s_instance = new DazBridgeService(nullptr);
        if (QCoreApplication::instance())
        {
            QObject::connect(
                QCoreApplication::instance(),
                &QCoreApplication::aboutToQuit,
                s_instance,
                &DazBridgeService::stop
            );
        }
    }
    return *s_instance;
}

bool DazBridgeService::ensureStarted(quint16 port)
{
    if (m_sceneBridge)
    {
        m_sceneBridge->setShuttingDown(false);
    }
    if (!m_listening && m_httpServer)
    {
        m_listening = m_httpServer->start(port);
    }
    if (m_listening)
    {
        startExternalHttpMcp(port);
    }
    return m_listening;
}

void DazBridgeService::stop()
{
    stopExternalHttpMcp();
    if (m_sceneBridge)
    {
        m_sceneBridge->setShuttingDown(true);
    }
    if (m_listening && m_httpServer)
    {
        m_httpServer->stop();
        m_listening = false;
    }
}

void DazBridgeService::startExternalHttpMcp(quint16 bridgePort)
{
    constexpr quint16 kMcpHttpPort = 18491;
    if (m_externalMcpProcess && m_externalMcpProcess->state() != QProcess::NotRunning)
    {
        return;
    }

    QString program;
    QStringList args;
    QStringList candidateExes;
    {
        QSettings reg(QStringLiteral("HKEY_LOCAL_MACHINE\\Software\\Pelogic\\Sketch2Pose"), QSettings::NativeFormat);
        const QString regDir = reg.value(QStringLiteral("InstallDir")).toString();
        if (!regDir.isEmpty())
        {
            candidateExes << QDir(regDir).filePath(QStringLiteral("sketch2pose-mcp.exe"));
        }
    }
    candidateExes << QStringLiteral("C:/Program Files/Pelogic/Sketch2Pose/sketch2pose-mcp.exe");
    for (const QString& cand : candidateExes)
    {
        if (QFileInfo::exists(cand))
        {
            program = cand;
            break;
        }
    }

    if (program.isEmpty())
    {
        const QString pyExe = PythonEnvManager::hostVenvPython();
        if (QFileInfo::exists(pyExe))
        {
            program = pyExe;
            args << QStringLiteral("-m") << QStringLiteral("sketch2pose.server");
        }
    }

    if (program.isEmpty())
    {
        return;
    }

    args << QStringLiteral("--transport") << QStringLiteral("streamable-http")
         << QStringLiteral("--host") << QStringLiteral("127.0.0.1")
         << QStringLiteral("--port") << QString::number(kMcpHttpPort)
         << QStringLiteral("--parent-pid") << QString::number(QCoreApplication::applicationPid());

    if (!m_externalMcpProcess)
    {
        m_externalMcpProcess = new QProcess(this);
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("DAZ_BRIDGE_HTTP_URL"), QString("http://127.0.0.1:%1").arg(bridgePort));
    m_externalMcpProcess->setProcessEnvironment(env);

#ifdef Q_OS_WIN
    m_externalMcpProcess->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* cpArgs) {
        cpArgs->flags |= CREATE_NO_WINDOW;
    });
#endif
    m_externalMcpProcess->start(program, args);
#ifdef Q_OS_WIN
    if (m_externalMcpProcess->waitForStarted(2000))
    {
        if (!m_externalMcpJob)
        {
            HANDLE job = CreateJobObjectW(nullptr, nullptr);
            if (job)
            {
                JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
                jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
                SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
                m_externalMcpJob = job;
            }
        }
        if (m_externalMcpJob)
        {
            const qint64 pid = m_externalMcpProcess->processId();
            if (pid > 0)
            {
                HANDLE hProc = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
                if (hProc)
                {
                    AssignProcessToJobObject(static_cast<HANDLE>(m_externalMcpJob), hProc);
                    CloseHandle(hProc);
                }
            }
        }
    }
#endif
}

void DazBridgeService::stopExternalHttpMcp()
{
#ifdef Q_OS_WIN
    if (m_externalMcpJob)
    {
        TerminateJobObject(static_cast<HANDLE>(m_externalMcpJob), 0);
        CloseHandle(static_cast<HANDLE>(m_externalMcpJob));
        m_externalMcpJob = nullptr;
    }
#endif
    if (!m_externalMcpProcess)
    {
        return;
    }
    if (m_externalMcpProcess->state() != QProcess::NotRunning)
    {
        m_externalMcpProcess->terminate();
        if (!m_externalMcpProcess->waitForFinished(1200))
        {
            m_externalMcpProcess->kill();
            m_externalMcpProcess->waitForFinished(500);
        }
    }
}

bool DazBridgeService::isListening() const
{
    return m_listening;
}

quint16 DazBridgeService::port() const
{
    return m_httpServer ? m_httpServer->port() : 0;
}

QJsonObject DazBridgeService::executeCommand(const QString& action, const QJsonObject& params)
{
    if (!m_sceneBridge)
    {
        return QJsonObject{{"ok", false}, {"error", "DazSceneBridge not initialized."}};
    }
    return m_sceneBridge->executeCommand(action, params);
}

QString DazBridgeService::activeFigureLabel() const
{
    if (!m_sceneBridge)
    {
        return QString();
    }
    const QJsonObject st = m_sceneBridge->executeCommand(QStringLiteral("get_status"), QJsonObject());
    const QJsonArray figs = st.value("figures").toArray();
    if (figs.isEmpty())
    {
        return QString();
    }

    for (const QJsonValue& v : figs)
    {
        const QJsonObject f = v.toObject();
        if (f.value("isSelected").toBool(false))
        {
            return f.value("label").toString(f.value("name").toString());
        }
    }

    const QJsonObject first = figs.at(0).toObject();
    return first.value("label").toString(first.value("name").toString());
}

void DazBridgeService::requestExternalPoseEditor(const QString& docPath)
{
    if (docPath.isEmpty() || m_internalTurnActive.load() || KeypointEditorDialog::isEditorOpen())
    {
        return;
    }
    QTimer::singleShot(25, this, [this, docPath]() {
        if (m_internalTurnActive.load() || KeypointEditorDialog::isEditorOpen())
        {
            return;
        }
        QString finalPath;
        QJsonObject finalDoc;
        QString err;
        if (KeypointEditorDialog::openDocumentModal(docPath, nullptr, &finalPath, &finalDoc, &err))
        {
            emit poseWorkflowAccepted(finalPath, finalDoc);
        }
    });
}
