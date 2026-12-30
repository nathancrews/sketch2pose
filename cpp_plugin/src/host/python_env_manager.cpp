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

#include "host/python_env_manager.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>

PythonEnvManager::PythonEnvManager(QObject* parent)
    : QObject(parent)
{
}

QString PythonEnvManager::bundledPythonDir()
{
    QStringList roots;
    const QString envDir = qEnvironmentVariable("SKETCH2POSE_INSTALL_DIR").trimmed();
    if (!envDir.isEmpty())
    {
        roots << QDir::fromNativeSeparators(envDir);
    }
#ifdef Q_OS_WIN
    {
        QSettings reg(QStringLiteral("HKEY_LOCAL_MACHINE\\Software\\Pelogic\\Sketch2Pose"), QSettings::NativeFormat);
        const QString regDir = reg.value(QStringLiteral("InstallDir")).toString().trimmed();
        if (!regDir.isEmpty())
        {
            roots << QDir::fromNativeSeparators(regDir);
        }
    }
#endif
    roots << QStringLiteral("C:/Program Files/Pelogic/Sketch2Pose");

    for (const QString& root : roots)
    {
        const QString pyDir = QDir(root).filePath(QStringLiteral("python"));
        if (QFileInfo::exists(QDir(pyDir).filePath(QStringLiteral("python.exe"))))
        {
            return pyDir;
        }
    }
    return QString();
}

QString PythonEnvManager::hostVenvDir()
{
    const QString bundled = bundledPythonDir();
    if (!bundled.isEmpty())
    {
        return bundled;
    }
    const QString local = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return QDir::fromNativeSeparators(QDir(local).filePath("Sketch2Pose/python_env"));
}

QString PythonEnvManager::hostVenvPython()
{
    const QString bundled = bundledPythonDir();
    if (!bundled.isEmpty())
    {
        return QDir(bundled).filePath(QStringLiteral("python.exe"));
    }
    return QDir(hostVenvDir()).filePath("Scripts/python.exe");
}

bool PythonEnvManager::isManagedVenvReady()
{
    return QFileInfo::exists(hostVenvPython());
}

QString PythonEnvManager::resolvePythonExecutable()
{
    const QString venvPy = hostVenvPython();
    if (QFileInfo::exists(venvPy))
    {
        return venvPy;
    }

    const QString localPrograms = QDir::fromNativeSeparators(
        qEnvironmentVariable("LOCALAPPDATA") + "/Programs/Python"
    );
    if (QDir(localPrograms).exists())
    {
        QStringList found;
        QDirIterator it(localPrograms, QStringList{"python.exe"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
        {
            found.append(QDir::fromNativeSeparators(it.next()));
        }
        found.sort();
        if (!found.isEmpty())
        {
            return found.last();
        }
    }

    return QStringLiteral("python");
}

QString PythonEnvManager::resolveSetupScriptPath()
{
    const QStringList candidates{
        QStringLiteral("C:/Program Files/Pelogic/Sketch2Pose/scripts/Setup-PythonEnv.ps1"),
        QStringLiteral("D:/Projects/sketch2pose/scripts/Setup-PythonEnv.ps1")
    };
    for (const QString& path : candidates)
    {
        if (QFileInfo::exists(path))
        {
            return path;
        }
    }
    return QString();
}

QString PythonEnvManager::statusSummary()
{
    if (!bundledPythonDir().isEmpty())
    {
        return QString("Bundled portable Python 3.13 ready (offline): %1").arg(hostVenvPython());
    }
    if (isManagedVenvReady())
    {
        return QString("Standalone Python venv ready: %1").arg(hostVenvPython());
    }
    return QString("Standalone Python venv not initialized (fallback interpreter: %1)").arg(resolvePythonExecutable());
}

QJsonObject PythonEnvManager::runPythonToolSchema()
{
    return QJsonObject{
        {"type", "object"},
        {"properties", QJsonObject{
            {"script", QJsonObject{
                {"type", "string"},
                {"description", "Inline Python 3 source code for local file/math/mesh processing outside DAZ Studio. Do NOT use for DAZ posing when sketch2pose__* tools are available."}
            }},
            {"script_path", QJsonObject{
                {"type", "string"},
                {"description", "Path to an existing .py file to execute if 'script' is omitted."}
            }},
            {"working_dir", QJsonObject{
                {"type", "string"},
                {"description", "Optional working directory for the Python process."}
            }},
            {"timeout_sec", QJsonObject{
                {"type", "integer"},
                {"description", "Execution timeout in seconds (1..300, default 120)."}
            }}
        }}
    };
}

void PythonEnvManager::bootstrapEnvironmentAsync(
    std::function<void(bool ok, const QString& output)> callback)
{
    const QString scriptPath = resolveSetupScriptPath();
    if (scriptPath.isEmpty())
    {
        if (callback)
        {
            callback(false, QStringLiteral("Setup-PythonEnv.ps1 was not found in the installation directory."));
        }
        return;
    }

    auto* proc = new QProcess(this);
    QPointer<PythonEnvManager> self(this);

    connect(
        proc,
        QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
        this,
        [self, proc, callback](int exitCode, QProcess::ExitStatus status) {
            const QString out = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
            const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
            proc->deleteLater();
            if (!self || !callback)
            {
                return;
            }
            const bool ok = (status == QProcess::NormalExit && exitCode == 0 && isManagedVenvReady());
            QString combined = out;
            if (!err.isEmpty())
            {
                combined += (combined.isEmpty() ? QString() : QStringLiteral("\n")) + err;
            }
            callback(ok, combined);
        }
    );

    proc->start(
        QStringLiteral("powershell.exe"),
        QStringList{
            QStringLiteral("-NoProfile"),
            QStringLiteral("-ExecutionPolicy"),
            QStringLiteral("Bypass"),
            QStringLiteral("-File"),
            scriptPath
        }
    );
}

void PythonEnvManager::runScriptAsync(
    const QString& inlineScript,
    const QString& scriptPath,
    const QString& workingDir,
    int timeoutSec,
    std::function<void(const QJsonObject& mcpResult)> callback)
{
    auto finishWithPayload = [callback](const QJsonObject& payload) {
        if (!callback)
        {
            return;
        }
        const QString text = QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Indented));
        callback(QJsonObject{
            {"result", QJsonObject{
                {"content", QJsonArray{
                    QJsonObject{{"type", "text"}, {"text", text}}
                }}
            }}
        });
    };

    if (inlineScript.trimmed().isEmpty() && scriptPath.trimmed().isEmpty())
    {
        finishWithPayload(QJsonObject{{"ok", false}, {"error", "Provide either 'script' or 'script_path'."}});
        return;
    }

    QString targetScriptPath = scriptPath.trimmed();
    QString tempFileToDelete;
    if (!inlineScript.trimmed().isEmpty())
    {
        const QString tempDir = QDir::tempPath() + "/daz_ai_host_py";
        QDir().mkpath(tempDir);
        tempFileToDelete = QString("%1/run_%2.py")
            .arg(tempDir, QString::number(QDateTime::currentMSecsSinceEpoch()));
        QFile tempFile(tempFileToDelete);
        if (!tempFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
        {
            finishWithPayload(QJsonObject{{"ok", false}, {"error", "Could not write temporary Python script."}});
            return;
        }
        tempFile.write(inlineScript.toUtf8());
        tempFile.close();
        targetScriptPath = tempFileToDelete;
    }
    else if (!QFileInfo::exists(targetScriptPath))
    {
        finishWithPayload(QJsonObject{{"ok", false}, {"error", "script_path not found: " + targetScriptPath}});
        return;
    }

    const QString pyExe = resolvePythonExecutable();
    auto* proc = new QProcess(this);
    auto* timer = new QTimer(proc);
    timer->setSingleShot(true);

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("DAZ_BRIDGE_HTTP_URL", "http://127.0.0.1:18490");
    env.insert("SKETCH2POSE_HTTP_URL", "http://127.0.0.1:18490");
    proc->setProcessEnvironment(env);

    if (!workingDir.trimmed().isEmpty() && QDir(workingDir.trimmed()).exists())
    {
        proc->setWorkingDirectory(workingDir.trimmed());
    }

    auto elapsed = std::make_shared<QElapsedTimer>();
    elapsed->start();
    auto completed = std::make_shared<bool>(false);

    const int clampedTimeoutSec = std::max(1, std::min(300, timeoutSec > 0 ? timeoutSec : 120));

    connect(timer, &QTimer::timeout, proc, [proc, tempFileToDelete, clampedTimeoutSec, completed, finishWithPayload]() {
        if (*completed)
        {
            return;
        }
        *completed = true;
        proc->kill();
        if (!tempFileToDelete.isEmpty())
        {
            QFile::remove(tempFileToDelete);
        }
        finishWithPayload(QJsonObject{
            {"ok", false},
            {"error", QString("Python script timed out after %1s.").arg(clampedTimeoutSec)}
        });
        proc->deleteLater();
    });

    connect(
        proc,
        QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
        this,
        [proc, timer, tempFileToDelete, pyExe, elapsed, completed, finishWithPayload](int exitCode, QProcess::ExitStatus status) {
            if (*completed)
            {
                return;
            }
            *completed = true;
            timer->stop();

            const QString stdOut = QString::fromUtf8(proc->readAllStandardOutput());
            const QString stdErr = QString::fromUtf8(proc->readAllStandardError());
            if (!tempFileToDelete.isEmpty())
            {
                QFile::remove(tempFileToDelete);
            }

            finishWithPayload(QJsonObject{
                {"ok", status == QProcess::NormalExit && exitCode == 0},
                {"python_executable", pyExe},
                {"exit_code", exitCode},
                {"elapsed_ms", static_cast<double>(elapsed->elapsed())},
                {"stdout", stdOut.right(16000)},
                {"stderr", stdErr.right(8000)}
            });
            proc->deleteLater();
        }
    );

    connect(proc, &QProcess::errorOccurred, this, [proc, timer, tempFileToDelete, completed, finishWithPayload](QProcess::ProcessError) {
        if (*completed)
        {
            return;
        }
        *completed = true;
        timer->stop();
        if (!tempFileToDelete.isEmpty())
        {
            QFile::remove(tempFileToDelete);
        }
        finishWithPayload(QJsonObject{
            {"ok", false},
            {"error", "Failed to start Python interpreter: " + proc->errorString()}
        });
        proc->deleteLater();
    });

    timer->start(clampedTimeoutSec * 1000);
    proc->start(pyExe, QStringList{targetScriptPath});
}
