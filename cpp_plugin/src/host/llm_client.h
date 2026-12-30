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
#include <functional>
#include <memory>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QStringList>

#include "host/agent_settings.h"
#include "host/credential_vault.h"

class McpHub;
class QComboBox;

struct ModelDescriptor
{
    QString id;
    bool supportsVision = false;
    bool bestForPose = false;
    QString costTier;
    double blendedPerMillionUsd = -1.0;

    QString displayLabel() const;
};

struct McpToolCallResult
{
    QString text;
    QList<QPair<QString, QString>> images; // (mimeType, base64Data)
};

struct LlmConversationSnapshot
{
    QJsonArray openAiHistory;
    QJsonArray geminiHistory;
    QJsonArray anthropicHistory;
};

/**
 * Multi-provider multimodal SSE streaming LLM client (Gemini 2.5/3.x with API Key or Google OAuth 2.0,
 * OpenRouter SSO with live reasoning stream, OpenAI-compatible, Anthropic) using pure WinHTTP +
 * non-blocking async MCP tool calls and instant cancellation support.
 */
class LlmClient : public QObject
{
    Q_OBJECT
public:
    explicit LlmClient(McpHub* mcpHub, CredentialVault* vault, QObject* parent = nullptr);

    bool isBusy() const { return m_isBusy; }
    void cancelActiveRequest();

    void clearConversation();
    LlmConversationSnapshot snapshotConversation() const;
    void restoreConversation(const LlmConversationSnapshot& snap);

    void runPrompt(
        const AgentSettings& settings,
        const QString& userText,
        const QStringList& attachmentPaths
    );

    void fetchModels(
        const ProviderEndpointConfig& prov,
        const ProviderCredential& cred,
        std::function<void(const QStringList& models, const QString& statusText)> callback
    );
    void fetchModelDescriptors(
        const ProviderEndpointConfig& prov,
        const ProviderCredential& cred,
        std::function<void(const QList<ModelDescriptor>& models, const QString& statusText)> callback
    );
    static void populateAnnotatedModelCombo(
        QComboBox* combo,
        const QList<ModelDescriptor>& models,
        const QString& selectModelId
    );
    static QString selectedModelId(const QComboBox* combo);
    void fetchOpenRouterCredits(
        const ProviderCredential& cred,
        std::function<void(bool ok, const QString& summaryText)> callback
    );
    void testProviderConnection(
        const ProviderEndpointConfig& prov,
        const ProviderCredential& cred,
        const QString& modelId,
        std::function<void(bool ok, const QString& detail)> callback
    );
    static QStringList curatedModelsForProvider(const QString& providerId);

signals:
    void statusMessage(const QString& msg);
    void diagnosticTrace(const QString& line);
    void thoughtDelta(const QString& delta);
    void textDelta(const QString& delta);
    void toolCallStarted(const QString& toolName, const QString& argsJson);
    void toolCallFinished(
        const QString& toolName,
        const QString& resultText,
        const QList<QPair<QString, QString>>& images
    );
    void usageUpdated(
        const QString& providerId,
        const QString& modelId,
        int promptTokens,
        int completionTokens,
        int totalTokens
    );
    void assistantReply(const QString& finalText);
    void turnCancelled();
    void errorOccurred(const QString& err);

private:
    void dispatchWithCredential(
        const AgentSettings& settings,
        const ProviderEndpointConfig& prov,
        const ProviderCredential& cred,
        const QString& userText,
        const QStringList& attachmentPaths,
        std::shared_ptr<std::atomic<bool>> cancelToken
    );
    void refreshGoogleOAuthAndDispatch(
        const AgentSettings& settings,
        const ProviderEndpointConfig& prov,
        const ProviderCredential& cred,
        const QString& userText,
        const QStringList& attachmentPaths,
        std::shared_ptr<std::atomic<bool>> cancelToken
    );

    void stepGemini(
        const ProviderEndpointConfig& prov,
        const ProviderCredential& cred,
        const QString& model,
        const QString& systemPrompt,
        QJsonArray contents,
        int turn,
        bool allowThinkingConfig,
        std::shared_ptr<std::atomic<bool>> cancelToken
    );
    void stepOpenAi(
        const ProviderEndpointConfig& prov,
        const ProviderCredential& cred,
        const QString& model,
        QJsonArray messages,
        int turn,
        std::shared_ptr<std::atomic<bool>> cancelToken
    );
    void stepAnthropic(
        const ProviderEndpointConfig& prov,
        const ProviderCredential& cred,
        const QString& model,
        const QString& systemPrompt,
        QJsonArray messages,
        int turn,
        std::shared_ptr<std::atomic<bool>> cancelToken
    );

    void executeToolCallsSequentially(
        const QList<QPair<QString, QJsonObject>>& calls,
        int index,
        QList<McpToolCallResult> accumulatedResults,
        std::shared_ptr<std::atomic<bool>> cancelToken,
        std::function<void(const QList<McpToolCallResult>&)> onAllDone
    );

    McpHub* m_mcpHub = nullptr;
    CredentialVault* m_vault = nullptr;
    bool m_isBusy = false;
    // Set when the AI annotated keypoints for review; posing tools stay blocked until the user's next message.
    bool m_awaitingKeypointConfirmation = false;
    bool m_annotatedThisTurn = false;
    std::shared_ptr<std::atomic<bool>> m_activeCancelToken;
    QJsonArray m_openAiHistory;
    QJsonArray m_geminiHistory;
    QJsonArray m_anthropicHistory;
};
