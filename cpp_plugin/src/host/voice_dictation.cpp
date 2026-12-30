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

#include "host/voice_dictation.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QPointer>
#include <QProcess>

#include <cstring>

#include "host/credential_vault.h"
#include "host/python_env_manager.h"
#include "host/winhttp_client.h"

namespace {

QByteArray makeWavHeader(quint32 pcmByteLen, quint32 sampleRate = 16000, quint16 bitsPerSample = 16, quint16 channels = 1)
{
    const quint32 byteRate = sampleRate * channels * (bitsPerSample / 8);
    const quint16 blockAlign = static_cast<quint16>(channels * (bitsPerSample / 8));
    const quint32 chunkSize = 36 + pcmByteLen;

    QByteArray hdr(44, Qt::Uninitialized);
    char* p = hdr.data();
    std::memcpy(p + 0, "RIFF", 4);
    std::memcpy(p + 4, &chunkSize, 4);
    std::memcpy(p + 8, "WAVE", 4);
    std::memcpy(p + 12, "fmt ", 4);
    const quint32 subchunk1Size = 16;
    const quint16 audioFormat = 1; // PCM
    std::memcpy(p + 16, &subchunk1Size, 4);
    std::memcpy(p + 20, &audioFormat, 2);
    std::memcpy(p + 22, &channels, 2);
    std::memcpy(p + 24, &sampleRate, 4);
    std::memcpy(p + 28, &byteRate, 4);
    std::memcpy(p + 32, &blockAlign, 2);
    std::memcpy(p + 34, &bitsPerSample, 2);
    std::memcpy(p + 36, "data", 4);
    std::memcpy(p + 40, &pcmByteLen, 4);
    return hdr;
}

} // namespace

VoiceDictationService::VoiceDictationService(CredentialVault* vault, QObject* parent)
    : QObject(parent)
    , m_vault(vault)
{
}

VoiceDictationService::~VoiceDictationService()
{
    if (m_recording && m_hWaveIn)
    {
        m_stopping = true;
        waveInReset(m_hWaveIn);
        for (int i = 0; i < kBufferCount; ++i)
        {
            waveInUnprepareHeader(m_hWaveIn, &m_headers[i], sizeof(WAVEHDR));
        }
        waveInClose(m_hWaveIn);
        m_hWaveIn = nullptr;
        m_recording = false;
    }
}

void CALLBACK VoiceDictationService::waveInCallback(
    HWAVEIN,
    UINT uMsg,
    DWORD_PTR dwInstance,
    DWORD_PTR dwParam1,
    DWORD_PTR)
{
    if (uMsg == WIM_DATA && dwInstance != 0 && dwParam1 != 0)
    {
        auto* self = reinterpret_cast<VoiceDictationService*>(dwInstance);
        auto* hdr = reinterpret_cast<WAVEHDR*>(dwParam1);
        self->onBufferDone(hdr);
    }
}

void VoiceDictationService::onBufferDone(WAVEHDR* hdr)
{
    if (hdr->dwBytesRecorded > 0 && hdr->lpData)
    {
        QMutexLocker lock(&m_pcmMutex);
        m_pcmData.append(hdr->lpData, static_cast<qsizetype>(hdr->dwBytesRecorded));
    }
    if (m_recording && !m_stopping && m_hWaveIn)
    {
        waveInAddBuffer(m_hWaveIn, hdr, sizeof(WAVEHDR));
    }
}

bool VoiceDictationService::startRecording(QString* errorOut)
{
    if (m_recording)
    {
        return true;
    }
    {
        QMutexLocker lock(&m_pcmMutex);
        m_pcmData.clear();
    }
    m_stopping = false;

    WAVEFORMATEX fmt{};
    fmt.wFormatTag = WAVE_FORMAT_PCM;
    fmt.nChannels = 1;
    fmt.nSamplesPerSec = 16000;
    fmt.wBitsPerSample = 16;
    fmt.nBlockAlign = 2;
    fmt.nAvgBytesPerSec = 32000;

    const MMRESULT openRes = waveInOpen(
        &m_hWaveIn,
        WAVE_MAPPER,
        &fmt,
        reinterpret_cast<DWORD_PTR>(&VoiceDictationService::waveInCallback),
        reinterpret_cast<DWORD_PTR>(this),
        CALLBACK_FUNCTION
    );
    if (openRes != MMSYSERR_NOERROR)
    {
        if (errorOut)
        {
            *errorOut = QString("Could not open microphone (winmm error %1).").arg(openRes);
        }
        return false;
    }

    for (int i = 0; i < kBufferCount; ++i)
    {
        m_buffers[i].resize(kBufferBytes);
        std::memset(&m_headers[i], 0, sizeof(WAVEHDR));
        m_headers[i].lpData = m_buffers[i].data();
        m_headers[i].dwBufferLength = kBufferBytes;
        waveInPrepareHeader(m_hWaveIn, &m_headers[i], sizeof(WAVEHDR));
        waveInAddBuffer(m_hWaveIn, &m_headers[i], sizeof(WAVEHDR));
    }

    m_recording = true;
    waveInStart(m_hWaveIn);
    emit recordingStarted();
    return true;
}

QByteArray VoiceDictationService::buildWavBytes() const
{
    QMutexLocker lock(&m_pcmMutex);
    if (m_pcmData.isEmpty())
    {
        return QByteArray();
    }
    return makeWavHeader(static_cast<quint32>(m_pcmData.size())) + m_pcmData;
}

QString VoiceDictationService::resolveLocalSttScriptPath()
{
    const QStringList candidates{
        QStringLiteral("C:/Program Files/Pelogic/Sketch2Pose/scripts/local_stt.py"),
        QStringLiteral("D:/Projects/sketch2pose/scripts/local_stt.py")
    };
    for (const QString& p : candidates)
    {
        if (QFileInfo::exists(p))
        {
            return p;
        }
    }
    return QString();
}

void VoiceDictationService::stopAndTranscribe(const AgentSettings& settings)
{
    if (!m_recording || !m_hWaveIn)
    {
        return;
    }

    m_stopping = true;
    m_recording = false;
    waveInStop(m_hWaveIn);
    waveInReset(m_hWaveIn);
    for (int i = 0; i < kBufferCount; ++i)
    {
        waveInUnprepareHeader(m_hWaveIn, &m_headers[i], sizeof(WAVEHDR));
    }
    waveInClose(m_hWaveIn);
    m_hWaveIn = nullptr;

    const QByteArray wav = buildWavBytes();
    if (wav.size() <= 64)
    {
        emit transcriptionFailed("No audio captured from microphone.");
        return;
    }

    emit transcribing();

    if (settings.sttMode.compare("cloud", Qt::CaseInsensitive) != 0)
    {
        transcribeLocalWhisper(wav, settings);
    }
    else
    {
        transcribeCloud(wav, settings);
    }
}

void VoiceDictationService::transcribeLocalWhisper(const QByteArray& wav, const AgentSettings& settings)
{
    const QString scriptPath = resolveLocalSttScriptPath();
    if (!PythonEnvManager::isManagedVenvReady() || scriptPath.isEmpty())
    {
        transcribeCloud(wav, settings);
        return;
    }

    const QString tempDir = QDir::tempPath() + "/daz_ai_host_stt";
    QDir().mkpath(tempDir);
    const QString wavPath = QString("%1/voice_%2.wav")
        .arg(tempDir, QString::number(QDateTime::currentMSecsSinceEpoch()));

    QFile wavFile(wavPath);
    if (!wavFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        emit transcriptionFailed("Could not write temporary WAV file for local Whisper.");
        return;
    }
    wavFile.write(wav);
    wavFile.close();

    auto* proc = new QProcess(this);
    QPointer<VoiceDictationService> self(this);

    connect(
        proc,
        QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
        this,
        [self, proc, wavPath, wav, settings](int exitCode, QProcess::ExitStatus status) {
            QFile::remove(wavPath);
            const QString out = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
            const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
            proc->deleteLater();
            if (!self)
            {
                return;
            }
            if (status == QProcess::NormalExit && exitCode == 0)
            {
                emit self->transcriptionReady(out);
                return;
            }
            // If local Whisper failed (e.g. module missing), fall back to Cloud STT if signed in
            if (err.contains("No module named", Qt::CaseInsensitive))
            {
                self->transcribeCloud(wav, settings);
                return;
            }
            emit self->transcriptionFailed(
                err.isEmpty() ? QString("Local Whisper failed (exit %1).").arg(exitCode) : err.right(400)
            );
        }
    );

    proc->start(
        PythonEnvManager::hostVenvPython(),
        QStringList{scriptPath, wavPath, QStringLiteral("base.en")}
    );
}

void VoiceDictationService::transcribeCloud(const QByteArray& wav, const AgentSettings& settings)
{
    // Pick best available STT provider: Gemini -> OpenAI -> OpenRouter
    QString sttProvId = settings.activeProvider.toLower();
    ProviderCredential cred = m_vault ? m_vault->effectiveCredential(sttProvId) : ProviderCredential();
    if (!cred.hasAnySecret() || (sttProvId != "gemini" && sttProvId != "openrouter" && sttProvId != "openai"))
    {
        for (const QString& candidate : QStringList{"gemini", "openai", "openrouter"})
        {
            const ProviderCredential c = m_vault ? m_vault->effectiveCredential(candidate) : ProviderCredential();
            if (c.hasAnySecret())
            {
                sttProvId = candidate;
                cred = c;
                break;
            }
        }
    }

    if (!cred.hasAnySecret())
    {
        emit transcriptionFailed("No signed-in Gemini, OpenAI, or OpenRouter account for cloud voice transcription.");
        return;
    }

    const QString b64Wav = QString::fromLatin1(wav.toBase64());
    const QString prompt =
        "Transcribe the user's spoken request cleanly as plain text for a DAZ Studio 3D assistant "
        "(terms may include Genesis 9, pose, arm, elbow, hand, head, camera, zoom, render). Output only the transcript.";

    if (sttProvId == "gemini")
    {
        QMap<QString, QString> headers{{"Content-Type", "application/json"}};
        if (cred.authType.compare("oauth", Qt::CaseInsensitive) == 0 && !cred.accessToken.isEmpty())
        {
            headers.insert("Authorization", QString("Bearer %1").arg(cred.accessToken));
        }
        else
        {
            headers.insert("x-goog-api-key", cred.apiKey.trimmed());
        }

        const QJsonObject body{
            {"contents", QJsonArray{QJsonObject{
                {"role", "user"},
                {"parts", QJsonArray{
                    QJsonObject{{"inlineData", QJsonObject{{"mimeType", "audio/wav"}, {"data", b64Wav}}}},
                    QJsonObject{{"text", prompt}}
                }}
            }}}
        };

        WinHttpClient::postAsync(
            this,
            "https://generativelanguage.googleapis.com/v1beta/models/gemini-3-flash-preview:generateContent",
            headers,
            QJsonDocument(body).toJson(QJsonDocument::Compact),
            [this](const WinHttpResponse& resp) {
                if (!resp.isSuccess())
                {
                    emit transcriptionFailed(QString("Gemini STT failed: %1\n%2").arg(resp.errorText, QString::fromUtf8(resp.body).left(300)));
                    return;
                }
                const QJsonObject root = QJsonDocument::fromJson(resp.body).object();
                const QJsonArray parts = root.value("candidates").toArray().at(0).toObject()
                    .value("content").toObject().value("parts").toArray();
                QStringList out;
                for (const QJsonValue& pv : parts)
                {
                    const QString t = pv.toObject().value("text").toString();
                    if (!t.isEmpty())
                    {
                        out.append(t);
                    }
                }
                emit transcriptionReady(out.join(" ").trimmed());
            },
            30000
        );
        return;
    }

    const QString base = (sttProvId == "openrouter")
        ? QStringLiteral("https://openrouter.ai/api/v1")
        : QStringLiteral("https://api.openai.com/v1");
    const QString model = (sttProvId == "openrouter")
        ? QStringLiteral("google/gemini-3-flash-preview")
        : QStringLiteral("gpt-4o-mini-audio-preview");
    const QString secret = !cred.apiKey.trimmed().isEmpty() ? cred.apiKey.trimmed() : cred.accessToken.trimmed();

    QMap<QString, QString> headers{
        {"Content-Type", "application/json"},
        {"Authorization", QString("Bearer %1").arg(secret)}
    };
    const QJsonObject body{
        {"model", model},
        {"messages", QJsonArray{QJsonObject{
            {"role", "user"},
            {"content", QJsonArray{
                QJsonObject{{"type", "text"}, {"text", prompt}},
                QJsonObject{{"type", "input_audio"}, {"input_audio", QJsonObject{{"data", b64Wav}, {"format", "wav"}}}}
            }}
        }}}
    };
    WinHttpClient::postAsync(
        this,
        QString("%1/chat/completions").arg(base),
        headers,
        QJsonDocument(body).toJson(QJsonDocument::Compact),
        [this](const WinHttpResponse& resp) {
            if (!resp.isSuccess())
            {
                emit transcriptionFailed(QString("Cloud STT failed: %1\n%2").arg(resp.errorText, QString::fromUtf8(resp.body).left(300)));
                return;
            }
            const QString text = QJsonDocument::fromJson(resp.body).object()
                .value("choices").toArray().at(0).toObject()
                .value("message").toObject().value("content").toString().trimmed();
            emit transcriptionReady(text);
        },
        30000
    );
}
