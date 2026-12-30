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

#include <QDateTime>
#include <QJsonObject>
#include <QMap>
#include <QString>

struct ProviderCredential
{
    QString providerId;
    QString authType = "api_key"; // "api_key" | "oauth"
    QString apiKey;
    QString accessToken;
    QString refreshToken;
    QDateTime expiresAtUtc;
    QString accountLabel;

    bool hasAnySecret() const;
    bool hasValidOAuthToken() const;
    QString maskedSummary() const;

    QJsonObject toJson() const;
    static ProviderCredential fromJson(const QString& keyId, const QJsonObject& obj);
};

/**
 * Windows DPAPI (CurrentUser) credential store encrypted locally under
 * %LOCALAPPDATA%\Sketch2Pose\agent_credentials.bin.
 */
class CredentialVault
{
public:
    CredentialVault();

    void reload();

    ProviderCredential effectiveCredential(const QString& providerId) const;
    void saveApiKey(const QString& providerId, const QString& apiKey, const QString& accountLabel = QString());
    void clearCredential(const QString& providerId);
    void saveOAuthCredential(
        const QString& providerId,
        const QString& accessToken,
        const QString& refreshToken,
        const QDateTime& expiresAtUtc,
        const QString& accountLabel
    );

    static QString localCredentialsPath();
    static QString defaultGoogleOAuthClientId();
    static QString defaultGoogleOAuthClientSecret();

private:
    static QByteArray dpapiDecrypt(const QByteArray& encrypted, const QByteArray& entropy);
    static QByteArray dpapiEncrypt(const QByteArray& plain, const QByteArray& entropy);
    static QMap<QString, ProviderCredential> loadEncryptedFile(const QString& path);
    bool persistLocal() const;

    QMap<QString, ProviderCredential> m_store;
};
