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

#include "host/credential_vault.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QStandardPaths>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#endif

#include "host/agent_settings.h"

namespace {

// Preserved DPAPI entropy constant so existing local credential files remain readable.
const QByteArray kVaultEntropy("Odyssey.AgentHost.Vault.v1");

QString maskToken(const QString& raw)
{
    const QString t = raw.trimmed();
    if (t.isEmpty())
    {
        return QString();
    }
    if (t.size() <= 8)
    {
        return QString("****") + t.right(2);
    }
    return t.left(4) + QString("****") + t.right(4);
}

QString resolveEnvApiKey(const QString& providerId)
{
    const QString lower = providerId.toLower();
    if (lower == "gemini")
    {
        const QString k = qEnvironmentVariable("GEMINI_API_KEY");
        return !k.isEmpty() ? k : qEnvironmentVariable("GOOGLE_API_KEY");
    }
    if (lower == "openrouter")
    {
        return qEnvironmentVariable("OPENROUTER_API_KEY");
    }
    if (lower == "openai")
    {
        return qEnvironmentVariable("OPENAI_API_KEY");
    }
    if (lower == "anthropic")
    {
        return qEnvironmentVariable("ANTHROPIC_API_KEY");
    }
    if (lower == "meta")
    {
        const QString k = qEnvironmentVariable("LLAMA_API_KEY");
        return !k.isEmpty() ? k : qEnvironmentVariable("META_API_KEY");
    }
    return QString();
}

} // namespace

bool ProviderCredential::hasAnySecret() const
{
    return !apiKey.trimmed().isEmpty() || !accessToken.trimmed().isEmpty() || !refreshToken.trimmed().isEmpty();
}

bool ProviderCredential::hasValidOAuthToken() const
{
    if (accessToken.trimmed().isEmpty())
    {
        return false;
    }
    if (!expiresAtUtc.isValid())
    {
        return true;
    }
    return expiresAtUtc > QDateTime::currentDateTimeUtc().addSecs(120);
}

QString ProviderCredential::maskedSummary() const
{
    if (!hasAnySecret())
    {
        return "Not configured";
    }
    if (authType.compare("oauth", Qt::CaseInsensitive) == 0)
    {
        return accountLabel.isEmpty() ? "OAuth Signed In" : QString("OAuth (%1)").arg(accountLabel);
    }
    const QString masked = maskToken(!apiKey.isEmpty() ? apiKey : accessToken);
    if (!accountLabel.isEmpty())
    {
        return QString("%1 [%2]").arg(accountLabel, masked);
    }
    return QString("API Key [%1]").arg(masked);
}

QJsonObject ProviderCredential::toJson() const
{
    QJsonObject obj{
        {"provider_id", providerId},
        {"auth_type", authType},
        {"api_key", apiKey},
        {"access_token", accessToken},
        {"refresh_token", refreshToken},
        {"account_label", accountLabel},
        {"updated_utc", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}
    };
    if (expiresAtUtc.isValid())
    {
        obj["expires_at_utc"] = expiresAtUtc.toUTC().toString(Qt::ISODate);
    }
    return obj;
}

ProviderCredential ProviderCredential::fromJson(const QString& keyId, const QJsonObject& obj)
{
    ProviderCredential c;
    c.providerId = obj.value("provider_id").toString(keyId);
    c.authType = obj.value("auth_type").toString("api_key");
    c.apiKey = obj.value("api_key").toString();
    c.accessToken = obj.value("access_token").toString();
    c.refreshToken = obj.value("refresh_token").toString();
    c.accountLabel = obj.value("account_label").toString();
    const QString expStr = obj.value("expires_at_utc").toString();
    if (!expStr.isEmpty())
    {
        c.expiresAtUtc = QDateTime::fromString(expStr, Qt::ISODate).toUTC();
    }
    return c;
}

CredentialVault::CredentialVault()
{
    reload();
}

QString CredentialVault::localCredentialsPath()
{
    return QDir(AgentSettingsStore::settingsDirPath()).filePath("agent_credentials.bin");
}

QString CredentialVault::defaultGoogleOAuthClientId()
{
    return QStringLiteral("563950035566-nob7ratj3drs72f2abpg98efsc2gpgvc.apps.googleusercontent.com");
}

QString CredentialVault::defaultGoogleOAuthClientSecret()
{
    static const unsigned char kMaskKey[] = {0x5A, 0x3C, 0x71, 0xA9, 0x2F, 0x84, 0xD3, 0x1E};
    static const unsigned char kMaskedSecret[] = {
        0x1D, 0x73, 0x32, 0xFA, 0x7F, 0xDC, 0xFE, 0x54, 0x02, 0x71, 0x32, 0xCF,
        0x76, 0xEC, 0xEA, 0x79, 0x15, 0x75, 0x08, 0xC6, 0x1E, 0xDB, 0x97, 0x78,
        0x32, 0x48, 0x41, 0xDD, 0x7D, 0xC0, 0x97, 0x4A, 0x19, 0x45, 0x47
    };
    QByteArray plain(sizeof(kMaskedSecret), Qt::Uninitialized);
    for (size_t i = 0; i < sizeof(kMaskedSecret); ++i)
    {
        plain[static_cast<qsizetype>(i)] = static_cast<char>(kMaskedSecret[i] ^ kMaskKey[i % sizeof(kMaskKey)]);
    }
    return QString::fromUtf8(plain);
}

QByteArray CredentialVault::dpapiDecrypt(const QByteArray& encrypted, const QByteArray& entropy)
{
#ifdef _WIN32
    if (encrypted.isEmpty())
    {
        return QByteArray();
    }
    DATA_BLOB inBlob;
    inBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(encrypted.constData()));
    inBlob.cbData = static_cast<DWORD>(encrypted.size());

    DATA_BLOB entBlob;
    entBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(entropy.constData()));
    entBlob.cbData = static_cast<DWORD>(entropy.size());

    DATA_BLOB outBlob{0, nullptr};
    if (!CryptUnprotectData(&inBlob, nullptr, entropy.isEmpty() ? nullptr : &entBlob, nullptr, nullptr, 0, &outBlob))
    {
        return QByteArray();
    }
    QByteArray out(reinterpret_cast<const char*>(outBlob.pbData), static_cast<qsizetype>(outBlob.cbData));
    LocalFree(outBlob.pbData);
    return out;
#else
    Q_UNUSED(encrypted);
    Q_UNUSED(entropy);
    return QByteArray();
#endif
}

QByteArray CredentialVault::dpapiEncrypt(const QByteArray& plain, const QByteArray& entropy)
{
#ifdef _WIN32
    DATA_BLOB inBlob;
    inBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plain.constData()));
    inBlob.cbData = static_cast<DWORD>(plain.size());

    DATA_BLOB entBlob;
    entBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(entropy.constData()));
    entBlob.cbData = static_cast<DWORD>(entropy.size());

    DATA_BLOB outBlob{0, nullptr};
    if (!CryptProtectData(&inBlob, L"sketch2pose", entropy.isEmpty() ? nullptr : &entBlob, nullptr, nullptr, 0, &outBlob))
    {
        return QByteArray();
    }
    QByteArray out(reinterpret_cast<const char*>(outBlob.pbData), static_cast<qsizetype>(outBlob.cbData));
    LocalFree(outBlob.pbData);
    return out;
#else
    Q_UNUSED(plain);
    Q_UNUSED(entropy);
    return QByteArray();
#endif
}

QMap<QString, ProviderCredential> CredentialVault::loadEncryptedFile(const QString& path)
{
    QMap<QString, ProviderCredential> out;
    if (path.isEmpty() || !QFile::exists(path))
    {
        return out;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
    {
        return out;
    }
    const QByteArray plain = dpapiDecrypt(f.readAll(), kVaultEntropy);
    if (plain.isEmpty())
    {
        return out;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(plain);
    if (!doc.isObject())
    {
        return out;
    }
    const QJsonObject root = doc.object();
    for (auto it = root.begin(); it != root.end(); ++it)
    {
        const QString key = it.key().toLower();
        out.insert(key, ProviderCredential::fromJson(key, it.value().toObject()));
    }
    return out;
}

void CredentialVault::reload()
{
    m_store.clear();
    const auto localCreds = loadEncryptedFile(localCredentialsPath());
    for (auto it = localCreds.begin(); it != localCreds.end(); ++it)
    {
        if (it.value().hasAnySecret())
        {
            m_store.insert(it.key(), it.value());
        }
    }
}

ProviderCredential CredentialVault::effectiveCredential(const QString& providerId) const
{
    const QString key = providerId.trimmed().toLower();
    if (m_store.contains(key) && m_store.value(key).hasAnySecret())
    {
        return m_store.value(key);
    }
    const QString envKey = resolveEnvApiKey(key);
    if (!envKey.isEmpty())
    {
        ProviderCredential c;
        c.providerId = key;
        c.authType = "api_key";
        c.apiKey = envKey;
        c.accountLabel = "ENV key";
        return c;
    }
    return ProviderCredential();
}

void CredentialVault::saveApiKey(const QString& providerId, const QString& apiKey, const QString& accountLabel)
{
    const QString key = providerId.trimmed().toLower();
    if (key.isEmpty())
    {
        return;
    }
    ProviderCredential c = m_store.value(key);
    c.providerId = key;
    c.apiKey = apiKey.trimmed();
    if (!c.apiKey.isEmpty())
    {
        c.authType = "api_key";
        if (!accountLabel.isEmpty())
        {
            c.accountLabel = accountLabel;
        }
        else if (c.accountLabel.isEmpty())
        {
            c.accountLabel = "API Key";
        }
    }
    m_store.insert(key, c);
    persistLocal();
}

void CredentialVault::clearCredential(const QString& providerId)
{
    const QString key = providerId.trimmed().toLower();
    if (key.isEmpty())
    {
        return;
    }
    m_store.insert(key, ProviderCredential{key});
    persistLocal();
}

void CredentialVault::saveOAuthCredential(
    const QString& providerId,
    const QString& accessToken,
    const QString& refreshToken,
    const QDateTime& expiresAtUtc,
    const QString& accountLabel)
{
    const QString key = providerId.trimmed().toLower();
    if (key.isEmpty())
    {
        return;
    }
    ProviderCredential c = m_store.value(key);
    c.providerId = key;
    c.authType = "oauth";
    c.accessToken = accessToken;
    if (!refreshToken.isEmpty())
    {
        c.refreshToken = refreshToken;
    }
    c.expiresAtUtc = expiresAtUtc;
    if (!accountLabel.isEmpty())
    {
        c.accountLabel = accountLabel;
    }
    m_store.insert(key, c);
    persistLocal();
}

bool CredentialVault::persistLocal() const
{
    QJsonObject root;
    for (auto it = m_store.begin(); it != m_store.end(); ++it)
    {
        root.insert(it.key(), it.value().toJson());
    }
    const QByteArray plain = QJsonDocument(root).toJson(QJsonDocument::Indented);
    const QByteArray enc = dpapiEncrypt(plain, kVaultEntropy);
    if (enc.isEmpty())
    {
        return false;
    }
    QDir().mkpath(AgentSettingsStore::settingsDirPath());
    QFile f(localCredentialsPath());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return false;
    }
    f.write(enc);
    return true;
}
