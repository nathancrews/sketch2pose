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

#include <QByteArray>
#include <QMutex>
#include <QObject>
#include <QString>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>

#include "host/agent_settings.h"

class CredentialVault;

/**
 * 16 kHz / 16-bit mono PCM microphone capture via Win32 winmm.lib + cloud STT
 * using the user's configured Gemini, OpenRouter, or OpenAI credentials.
 */
class VoiceDictationService : public QObject
{
    Q_OBJECT
public:
    explicit VoiceDictationService(CredentialVault* vault, QObject* parent = nullptr);
    ~VoiceDictationService() override;

    bool isRecording() const { return m_recording; }
    bool startRecording(QString* errorOut = nullptr);
    void stopAndTranscribe(const AgentSettings& settings);

signals:
    void recordingStarted();
    void transcribing();
    void transcriptionReady(const QString& text);
    void transcriptionFailed(const QString& err);

private:
    static void CALLBACK waveInCallback(
        HWAVEIN hwi,
        UINT uMsg,
        DWORD_PTR dwInstance,
        DWORD_PTR dwParam1,
        DWORD_PTR dwParam2
    );
    void onBufferDone(WAVEHDR* hdr);
    QByteArray buildWavBytes() const;
    static QString resolveLocalSttScriptPath();
    void transcribeCloud(const QByteArray& wav, const AgentSettings& settings);
    void transcribeLocalWhisper(const QByteArray& wav, const AgentSettings& settings);

    CredentialVault* m_vault = nullptr;
    HWAVEIN m_hWaveIn = nullptr;
    bool m_recording = false;
    bool m_stopping = false;

    static constexpr int kBufferCount = 4;
    static constexpr int kBufferBytes = 3200; // 100ms at 16kHz 16-bit mono
    WAVEHDR m_headers[kBufferCount]{};
    QByteArray m_buffers[kBufferCount];

    mutable QMutex m_pcmMutex;
    QByteArray m_pcmData;
};
