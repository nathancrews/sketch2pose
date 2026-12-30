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

#include "host/oauth_broker.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QPointer>
#include <QRandomGenerator>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include <string>

#include "host/credential_vault.h"
#include "host/winhttp_client.h"

LoopbackOAuthBroker::LoopbackOAuthBroker(CredentialVault* vault, QObject* parent)
    : QObject(parent)
    , m_vault(vault)
{
    WSADATA wsaData{};
    WSAStartup(MAKEWORD(2, 2), &wsaData);

    m_timeoutTimer = new QTimer(this);
    m_timeoutTimer->setSingleShot(true);
    connect(m_timeoutTimer, &QTimer::timeout, this, [this]() {
        const QString prov = m_activeProvider;
        cancelActiveFlow();
        if (!prov.isEmpty())
        {
            emit signInFailed(prov, "Browser sign-in timed out after 3 minutes.");
        }
    });
}

LoopbackOAuthBroker::~LoopbackOAuthBroker()
{
    cancelActiveFlow();
    WSACleanup();
}

void LoopbackOAuthBroker::cancelActiveFlow()
{
    if (m_timeoutTimer)
    {
        m_timeoutTimer->stop();
    }
    m_listening = false;
    if (m_listenSock != static_cast<uintptr_t>(INVALID_SOCKET))
    {
        closesocket(static_cast<SOCKET>(m_listenSock));
        m_listenSock = static_cast<uintptr_t>(INVALID_SOCKET);
    }
    if (m_acceptThread.joinable())
    {
        m_acceptThread.join();
    }
    m_activeProvider.clear();
}

QByteArray LoopbackOAuthBroker::base64UrlEncode(const QByteArray& data)
{
    QByteArray b64 = data.toBase64();
    b64.replace('+', '-');
    b64.replace('/', '_');
    while (b64.endsWith('='))
    {
        b64.chop(1);
    }
    return b64;
}

QPair<QString, QString> LoopbackOAuthBroker::createPkcePair()
{
    QByteArray raw(32, Qt::Uninitialized);
    for (int i = 0; i < 32; ++i)
    {
        raw[i] = static_cast<char>(QRandomGenerator::system()->bounded(256));
    }
    const QByteArray verifier = base64UrlEncode(raw);
    const QByteArray hash = QCryptographicHash::hash(verifier, QCryptographicHash::Sha256);
    const QByteArray challenge = base64UrlEncode(hash);
    return qMakePair(QString::fromLatin1(verifier), QString::fromLatin1(challenge));
}

void LoopbackOAuthBroker::startSignIn(const QString& providerId, const AgentSettings& settings)
{
    cancelActiveFlow();

    const QString norm = providerId.trimmed().toLower();
    m_activeProvider = norm;

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET)
    {
        emit signInFailed(norm, "Could not create loopback socket.");
        return;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(norm == "openai" ? 1455 : 0);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR)
    {
        addr.sin_port = 0;
        if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR)
        {
            closesocket(s);
            emit signInFailed(norm, "Could not bind loopback callback server.");
            return;
        }
    }
    if (listen(s, 4) == SOCKET_ERROR)
    {
        closesocket(s);
        emit signInFailed(norm, "Could not listen on loopback callback server.");
        return;
    }

    sockaddr_in boundAddr{};
    int addrLen = sizeof(boundAddr);
    getsockname(s, reinterpret_cast<sockaddr*>(&boundAddr), &addrLen);
    const quint16 port = ntohs(boundAddr.sin_port);

    m_listenSock = static_cast<uintptr_t>(s);
    m_listening = true;
    m_acceptThread = std::thread(&LoopbackOAuthBroker::acceptCallbackLoop, this);

    const auto pkce = createPkcePair();
    m_codeVerifier = pkce.first;
    const QString challenge = pkce.second;
    m_expectedState = QUuid::createUuid().toString(QUuid::Id128);

    QUrl authUrl;
    if (norm == "openrouter")
    {
        m_redirectUri = QString("http://127.0.0.1:%1/callback").arg(port);
        authUrl = QUrl("https://openrouter.ai/auth");
        QUrlQuery q;
        q.addQueryItem("callback_url", m_redirectUri);
        q.addQueryItem("code_challenge", challenge);
        q.addQueryItem("code_challenge_method", "S256");
        authUrl.setQuery(q);
    }
    else if (norm == "gemini" || norm == "google")
    {
        m_activeProvider = "gemini";
        const ProviderEndpointConfig* cfg = settings.findProvider("gemini");
        m_clientId = (cfg && !cfg->oauthClientId.trimmed().isEmpty())
            ? cfg->oauthClientId.trimmed()
            : qEnvironmentVariable("GOOGLE_OAUTH_CLIENT_ID");
        if (m_clientId.isEmpty())
        {
            m_clientId = CredentialVault::defaultGoogleOAuthClientId();
        }
        m_clientSecret = (cfg && !cfg->oauthClientSecret.trimmed().isEmpty())
            ? cfg->oauthClientSecret.trimmed()
            : qEnvironmentVariable("GOOGLE_OAUTH_CLIENT_SECRET");
        if (m_clientSecret.isEmpty())
        {
            m_clientSecret = CredentialVault::defaultGoogleOAuthClientSecret();
        }

        m_redirectUri = QString("http://127.0.0.1:%1/callback").arg(port);
        authUrl = QUrl("https://accounts.google.com/o/oauth2/v2/auth");
        QUrlQuery q;
        q.addQueryItem("client_id", m_clientId);
        q.addQueryItem("redirect_uri", m_redirectUri);
        q.addQueryItem("response_type", "code");
        q.addQueryItem("scope", "openid email profile https://www.googleapis.com/auth/cloud-platform");
        q.addQueryItem("code_challenge", challenge);
        q.addQueryItem("code_challenge_method", "S256");
        q.addQueryItem("access_type", "offline");
        q.addQueryItem("prompt", "consent");
        q.addQueryItem("state", m_expectedState);
        authUrl.setQuery(q);
    }
    else if (norm == "openai" || norm == "chatgpt")
    {
        m_activeProvider = "openai";
        m_clientId = QStringLiteral("app_EMoamEEZ73f0CkXaXp7hrann");
        m_redirectUri = QString("http://localhost:%1/auth/callback").arg(port);
        authUrl = QUrl("https://auth.openai.com/oauth/authorize");
        QUrlQuery q;
        q.addQueryItem("response_type", "code");
        q.addQueryItem("client_id", m_clientId);
        q.addQueryItem("redirect_uri", m_redirectUri);
        q.addQueryItem("scope", "openid profile email offline_access");
        q.addQueryItem("code_challenge", challenge);
        q.addQueryItem("code_challenge_method", "S256");
        q.addQueryItem("id_token_add_organizations", "true");
        q.addQueryItem("state", m_expectedState);
        authUrl.setQuery(q);
    }
    else
    {
        cancelActiveFlow();
        emit signInFailed(norm, QString("1-Click Browser Sign-In is supported for Google, OpenRouter, and OpenAI."));
        return;
    }

    m_timeoutTimer->start(180000);
    emit signInProgress(QString("Waiting for browser sign-in (%1)...").arg(m_activeProvider));
    QDesktopServices::openUrl(authUrl);
}

void LoopbackOAuthBroker::acceptCallbackLoop()
{
    QPointer<LoopbackOAuthBroker> self(this);
    while (m_listening)
    {
        SOCKET client = accept(static_cast<SOCKET>(m_listenSock), nullptr, nullptr);
        if (client == INVALID_SOCKET)
        {
            break;
        }
        char buf[4096];
        const int n = recv(client, buf, sizeof(buf) - 1, 0);
        if (n <= 0)
        {
            closesocket(client);
            continue;
        }
        buf[n] = '\0';
        const std::string raw(buf, static_cast<size_t>(n));
        const size_t sp1 = raw.find(' ');
        const size_t sp2 = (sp1 != std::string::npos) ? raw.find(' ', sp1 + 1) : std::string::npos;
        const std::string target = (sp1 != std::string::npos && sp2 != std::string::npos)
            ? raw.substr(sp1 + 1, sp2 - sp1 - 1)
            : std::string();

        const QString qTarget = QString::fromStdString(target);
        if (!qTarget.contains("callback", Qt::CaseInsensitive))
        {
            const char* notFound = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            send(client, notFound, static_cast<int>(strlen(notFound)), 0);
            closesocket(client);
            continue;
        }

        const QUrl parsedUrl(QString("http://127.0.0.1%1").arg(qTarget));
        const QUrlQuery query(parsedUrl);
        const QString errorParam = query.queryItemValue("error", QUrl::FullyDecoded);
        const QString errorDesc = query.queryItemValue("error_description", QUrl::FullyDecoded);
        const QString code = query.queryItemValue("code", QUrl::FullyDecoded);

        const bool ok = errorParam.isEmpty() && !code.isEmpty();
        const QString html = ok
            ? QStringLiteral(
                "<html><body style='font-family:Segoe UI,sans-serif;background:#14171c;color:#e8eef6;padding:40px;'>"
                "<h2>Sketch2Pose AI Host Signed In</h2>"
                "<p>Authentication succeeded. You can close this tab and return to DAZ Studio.</p>"
                "</body></html>")
            : QString(
                "<html><body style='font-family:Segoe UI,sans-serif;background:#14171c;color:#ffb4a9;padding:40px;'>"
                "<h2>Sign-In Failed</h2><p>%1</p></body></html>")
                .arg((!errorDesc.isEmpty() ? errorDesc : errorParam).toHtmlEscaped());

        const std::string htmlStr = html.toStdString();
        const std::string httpResp =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/html; charset=utf-8\r\n"
            "Connection: close\r\n"
            "Content-Length: " + std::to_string(htmlStr.size()) + "\r\n\r\n" + htmlStr;
        send(client, httpResp.data(), static_cast<int>(httpResp.size()), 0);
        shutdown(client, SD_BOTH);
        closesocket(client);

        m_listening = false;
        QMetaObject::invokeMethod(
            this,
            [self, qTarget]() {
                if (self)
                {
                    self->handleCallbackTarget(qTarget);
                }
            },
            Qt::QueuedConnection
        );
        break;
    }
}

void LoopbackOAuthBroker::handleCallbackTarget(const QString& reqTarget)
{
    const QString prov = m_activeProvider;
    cancelActiveFlow();
    m_activeProvider = prov;

    const QUrl parsedUrl(QString("http://127.0.0.1%1").arg(reqTarget));
    const QUrlQuery query(parsedUrl);
    const QString errorParam = query.queryItemValue("error", QUrl::FullyDecoded);
    const QString errorDesc = query.queryItemValue("error_description", QUrl::FullyDecoded);
    const QString code = query.queryItemValue("code", QUrl::FullyDecoded);
    const QString state = query.queryItemValue("state", QUrl::FullyDecoded);

    if (!errorParam.isEmpty() || code.isEmpty())
    {
        m_activeProvider.clear();
        emit signInFailed(prov, !errorDesc.isEmpty() ? errorDesc : (errorParam.isEmpty() ? "Missing authorization code." : errorParam));
        return;
    }

    if ((prov == "gemini" || prov == "openai") && state != m_expectedState)
    {
        m_activeProvider.clear();
        emit signInFailed(prov, "OAuth state mismatch.");
        return;
    }

    emit signInProgress(QString("Completing %1 token exchange...").arg(prov));
    if (prov == "openrouter")
    {
        exchangeOpenRouterCode(code);
    }
    else if (prov == "gemini")
    {
        exchangeGoogleCode(code);
    }
    else if (prov == "openai")
    {
        exchangeOpenAiCode(code);
    }
}

void LoopbackOAuthBroker::exchangeOpenRouterCode(const QString& code)
{
    const QJsonObject payload{
        {"code", code},
        {"code_verifier", m_codeVerifier},
        {"code_challenge_method", "S256"}
    };
    const QMap<QString, QString> headers{{"Content-Type", "application/json"}};
    WinHttpClient::postAsync(
        this,
        "https://openrouter.ai/api/v1/auth/keys",
        headers,
        QJsonDocument(payload).toJson(QJsonDocument::Compact),
        [this](const WinHttpResponse& resp) {
            m_activeProvider.clear();
            if (!resp.isSuccess())
            {
                emit signInFailed("openrouter", QString("OpenRouter key exchange failed: %1\n%2").arg(resp.errorText, QString::fromUtf8(resp.body)));
                return;
            }
            const QString apiKey = QJsonDocument::fromJson(resp.body).object().value("key").toString();
            if (apiKey.isEmpty())
            {
                emit signInFailed("openrouter", "OpenRouter did not return an API key.");
                return;
            }
            if (m_vault)
            {
                m_vault->saveApiKey("openrouter", apiKey, "OpenRouter SSO Connected");
            }
            emit signInSucceeded("openrouter", "OpenRouter SSO Connected");
        }
    );
}

void LoopbackOAuthBroker::exchangeGoogleCode(const QString& code)
{
    QUrlQuery form;
    form.addQueryItem("code", code);
    form.addQueryItem("client_id", m_clientId);
    form.addQueryItem("redirect_uri", m_redirectUri);
    form.addQueryItem("code_verifier", m_codeVerifier);
    form.addQueryItem("grant_type", "authorization_code");
    if (!m_clientSecret.isEmpty())
    {
        form.addQueryItem("client_secret", m_clientSecret);
    }

    const QMap<QString, QString> headers{{"Content-Type", "application/x-www-form-urlencoded"}};
    WinHttpClient::postAsync(
        this,
        "https://oauth2.googleapis.com/token",
        headers,
        form.toString(QUrl::FullyEncoded).toUtf8(),
        [this](const WinHttpResponse& resp) {
            if (!resp.isSuccess())
            {
                m_activeProvider.clear();
                emit signInFailed("gemini", QString("Google token exchange failed: %1\n%2").arg(resp.errorText, QString::fromUtf8(resp.body)));
                return;
            }
            const QJsonObject tok = QJsonDocument::fromJson(resp.body).object();
            const QString accessToken = tok.value("access_token").toString();
            const QString refreshToken = tok.value("refresh_token").toString();
            const QString scope = tok.value("scope").toString();
            const int expiresIn = tok.value("expires_in").toInt(3600);

            if (!scope.contains("cloud-platform", Qt::CaseInsensitive))
            {
                m_activeProvider.clear();
                emit signInFailed(
                    "gemini",
                    "Google sign-in succeeded, but the Google Cloud / Gemini API permission checkbox was not checked. Please sign in again and check all permission boxes."
                );
                return;
            }
            fetchGoogleUserEmailAndFinish(accessToken, refreshToken, expiresIn);
        }
    );
}

void LoopbackOAuthBroker::fetchGoogleUserEmailAndFinish(
    const QString& accessToken,
    const QString& refreshToken,
    int expiresIn)
{
    const QMap<QString, QString> headers{{"Authorization", QString("Bearer %1").arg(accessToken)}};
    WinHttpClient::getAsync(
        this,
        "https://www.googleapis.com/oauth2/v2/userinfo",
        headers,
        [this, accessToken, refreshToken, expiresIn](const WinHttpResponse& resp) {
            m_activeProvider.clear();
            const QString email = QJsonDocument::fromJson(resp.body).object().value("email").toString();
            const QString label = email.isEmpty() ? QStringLiteral("Google Signed In") : QString("Google: %1").arg(email);
            if (m_vault)
            {
                m_vault->saveOAuthCredential(
                    "gemini",
                    accessToken,
                    refreshToken,
                    QDateTime::currentDateTimeUtc().addSecs(expiresIn),
                    label
                );
            }
            emit signInSucceeded("gemini", label);
        }
    );
}

void LoopbackOAuthBroker::exchangeOpenAiCode(const QString& code)
{
    QUrlQuery form;
    form.addQueryItem("grant_type", "authorization_code");
    form.addQueryItem("client_id", m_clientId);
    form.addQueryItem("code", code);
    form.addQueryItem("redirect_uri", m_redirectUri);
    form.addQueryItem("code_verifier", m_codeVerifier);

    const QMap<QString, QString> headers{{"Content-Type", "application/x-www-form-urlencoded"}};
    WinHttpClient::postAsync(
        this,
        "https://auth.openai.com/oauth/token",
        headers,
        form.toString(QUrl::FullyEncoded).toUtf8(),
        [this](const WinHttpResponse& resp) {
            m_activeProvider.clear();
            if (!resp.isSuccess())
            {
                emit signInFailed("openai", QString("OpenAI token exchange failed: %1\n%2").arg(resp.errorText, QString::fromUtf8(resp.body)));
                return;
            }
            const QJsonObject tok = QJsonDocument::fromJson(resp.body).object();
            const QString accessToken = tok.value("access_token").toString();
            const QString refreshToken = tok.value("refresh_token").toString();
            const int expiresIn = tok.value("expires_in").toInt(3600);
            if (accessToken.isEmpty())
            {
                emit signInFailed("openai", "OpenAI sign-in did not return an access token.");
                return;
            }
            const QString label = QStringLiteral("ChatGPT / OpenAI Signed In");
            if (m_vault)
            {
                m_vault->saveOAuthCredential(
                    "openai",
                    accessToken,
                    refreshToken,
                    QDateTime::currentDateTimeUtc().addSecs(expiresIn),
                    label
                );
            }
            emit signInSucceeded("openai", label);
        }
    );
}
