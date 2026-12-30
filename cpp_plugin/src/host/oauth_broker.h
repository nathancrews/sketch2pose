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

#include <QObject>
#include <QString>

#include <atomic>
#include <thread>

#include "host/agent_settings.h"

class CredentialVault;
class QTimer;

/**
 * Browser-based OAuth 2.0 + PKCE loopback sign-in broker matching Odyssey.AgentHost:
 *   - Google Gemini ("gemini")
 *   - OpenRouter SSO ("openrouter" - Google / GitHub / Facebook / Email)
 *   - ChatGPT / OpenAI ("openai")
 * Uses pure Win32 Winsock2 for the loopback HTTP listener (zero Qt6Network dependency).
 */
class LoopbackOAuthBroker : public QObject
{
    Q_OBJECT
public:
    explicit LoopbackOAuthBroker(CredentialVault* vault, QObject* parent = nullptr);
    ~LoopbackOAuthBroker() override;

    void startSignIn(const QString& providerId, const AgentSettings& settings);
    void cancelActiveFlow();

signals:
    void signInProgress(const QString& message);
    void signInSucceeded(const QString& providerId, const QString& accountLabel);
    void signInFailed(const QString& providerId, const QString& error);

private:
    static QPair<QString, QString> createPkcePair();
    static QByteArray base64UrlEncode(const QByteArray& data);

    void acceptCallbackLoop();
    void handleCallbackTarget(const QString& reqTarget);
    void exchangeOpenRouterCode(const QString& code);
    void exchangeGoogleCode(const QString& code);
    void exchangeOpenAiCode(const QString& code);
    void fetchGoogleUserEmailAndFinish(const QString& accessToken, const QString& refreshToken, int expiresIn);

    CredentialVault* m_vault = nullptr;
    uintptr_t m_listenSock = static_cast<uintptr_t>(~0ULL);
    std::atomic<bool> m_listening{false};
    std::thread m_acceptThread;
    QTimer* m_timeoutTimer = nullptr;

    QString m_activeProvider;
    QString m_codeVerifier;
    QString m_expectedState;
    QString m_redirectUri;
    QString m_clientId;
    QString m_clientSecret;
};
