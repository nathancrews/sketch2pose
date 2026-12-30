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

#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

struct ProviderEndpointConfig
{
    QString id;
    QString displayName;
    QString protocol = "gemini"; // "gemini" | "openai_compatible" | "anthropic"
    QString baseUrl;
    QString defaultModel;
    QString reasoningModel;
    QString oauthClientId;
    QString oauthClientSecret;
    QMap<QString, QString> customHeaders;

    QJsonObject toJson() const;
    static ProviderEndpointConfig fromJson(const QJsonObject& obj);
};

struct McpServerConfigEntry
{
    QString id;
    QString displayName;
    QString command;
    QStringList args;
    QString workingDirectory;
    QMap<QString, QString> env;
    bool enabled = true;

    QJsonObject toJson() const;
    static McpServerConfigEntry fromJson(const QJsonObject& obj);
};

struct AgentSettings
{
    QString activeProvider = "openrouter";
    QString activeModel = "google/gemini-3.5-flash-lite";
    bool autoModelRouting = false;
    QString autoFastModel = "google/gemini-3.5-flash-lite";
    QString autoReasoningModel = "google/gemini-3.5-flash-lite";
    QString sttMode = "local"; // "local" | "cloud"
    QString lastAttachmentDir;
    QString systemPrompt;
    QVector<ProviderEndpointConfig> providers;
    QVector<McpServerConfigEntry> mcpServers;

    const ProviderEndpointConfig* findProvider(const QString& id) const;
    ProviderEndpointConfig* findProviderMutable(const QString& id);
    QJsonObject toJson() const;
    QJsonObject toMcpServersJson() const;
    bool applyMcpServersJson(const QJsonObject& root, QString* errorOut = nullptr);
    static AgentSettings fromJson(const QJsonObject& obj);
    static AgentSettings createDefault();
};

class AgentSettingsStore
{
public:
    static QString settingsDirPath();
    static QString settingsFilePath();
    static QString mcpJsonFilePath();
    static AgentSettings load();
    static bool save(const AgentSettings& settings);
};
