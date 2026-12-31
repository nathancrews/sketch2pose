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

#include "host/llm_client.h"

#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QJsonDocument>
#include <QMap>
#include <QUrlQuery>
#include <QUuid>

#include <algorithm>

#include "host/host_prompt_builder.h"
#include "host/mcp_hub.h"
#include "host/winhttp_client.h"

namespace {

bool isImageExtension(const QString& path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp" || ext == "gif" || ext == "bmp";
}

QString guessMimeType(const QString& path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == "png")
    {
        return "image/png";
    }
    if (ext == "webp")
    {
        return "image/webp";
    }
    if (ext == "gif")
    {
        return "image/gif";
    }
    return "image/jpeg";
}

McpToolCallResult extractMcpResult(const QJsonObject& resp)
{
    McpToolCallResult out;
    if (resp.contains("error"))
    {
        out.text = QString::fromUtf8(QJsonDocument(resp.value("error").toObject()).toJson(QJsonDocument::Compact));
        return out;
    }
    const QJsonObject res = resp.value("result").toObject();
    const QJsonArray content = res.value("content").toArray();
    QStringList parts;
    for (const QJsonValue& v : content)
    {
        const QJsonObject item = v.toObject();
        const QString type = item.value("type").toString();
        if (type == "text")
        {
            parts.append(item.value("text").toString());
        }
        else if (type == "image")
        {
            const QString data = item.value("data").toString();
            const QString mime = item.value("mimeType").toString("image/png");
            if (!data.isEmpty())
            {
                out.images.append(qMakePair(mime, data));
            }
        }
    }
    out.text = parts.isEmpty()
        ? QString::fromUtf8(QJsonDocument(res).toJson(QJsonDocument::Compact))
        : parts.join("\n");
    return out;
}

QMap<QString, QString> buildBaseHeaders(const ProviderEndpointConfig& prov)
{
    QMap<QString, QString> headers;
    headers.insert("Content-Type", "application/json");
    for (auto it = prov.customHeaders.begin(); it != prov.customHeaders.end(); ++it)
    {
        headers.insert(it.key(), it.value());
    }
    return headers;
}

QString extractOpenAiReasoningDelta(const QJsonObject& obj)
{
    const QString r1 = obj.value("reasoning").toString();
    if (!r1.isEmpty())
    {
        return r1;
    }
    const QString r2 = obj.value("reasoning_content").toString();
    if (!r2.isEmpty())
    {
        return r2;
    }
    if (obj.value("reasoning_details").isArray())
    {
        QString combined;
        for (const QJsonValue& v : obj.value("reasoning_details").toArray())
        {
            const QJsonObject d = v.toObject();
            const QString txt = !d.value("text").toString().isEmpty()
                ? d.value("text").toString()
                : d.value("summary").toString();
            combined += txt;
        }
        return combined;
    }
    return QString();
}

struct OpenAiStreamAccum
{
    QString text;
    int promptTokens = 0;
    int completionTokens = 0;
    int totalTokens = 0;
    struct ToolSlot
    {
        QString id;
        QString name;
        QString argsJson;
    };
    QMap<int, ToolSlot> tools;
};

struct GeminiToolCallItem
{
    QString name;
    QJsonObject args;
    QString thoughtSignature;
};

struct GeminiStreamAccum
{
    QString text;
    QList<GeminiToolCallItem> calls;
    int promptTokens = 0;
    int completionTokens = 0;
    int totalTokens = 0;
};

struct AnthropicStreamAccum
{
    QString text;
    QString thinking;
    int promptTokens = 0;
    int completionTokens = 0;
    struct BlockSlot
    {
        QString type;
        QString id;
        QString name;
        QString text;
        QString thinking;
        QString signature;
        QString inputJson;
    };
    QMap<int, BlockSlot> blocks;
};

} // namespace

LlmClient::LlmClient(McpHub* mcpHub, CredentialVault* vault, QObject* parent)
    : QObject(parent)
    , m_mcpHub(mcpHub)
    , m_vault(vault)
{
}

void LlmClient::cancelActiveRequest()
{
    if (m_activeCancelToken)
    {
        m_activeCancelToken->store(true);
        m_activeCancelToken.reset();
    }
    if (m_isBusy)
    {
        m_isBusy = false;
        emit diagnosticTrace("User cancelled active AI turn.");
        emit turnCancelled();
    }
}

void LlmClient::clearConversation()
{
    cancelActiveRequest();
    m_openAiHistory = QJsonArray();
    m_geminiHistory = QJsonArray();
    m_anthropicHistory = QJsonArray();
}

LlmConversationSnapshot LlmClient::snapshotConversation() const
{
    LlmConversationSnapshot snap;
    snap.openAiHistory = m_openAiHistory;
    snap.geminiHistory = m_geminiHistory;
    snap.anthropicHistory = m_anthropicHistory;
    return snap;
}

void LlmClient::restoreConversation(const LlmConversationSnapshot& snap)
{
    cancelActiveRequest();
    m_openAiHistory = snap.openAiHistory;
    m_geminiHistory = snap.geminiHistory;
    m_anthropicHistory = snap.anthropicHistory;
}

void LlmClient::runPrompt(
    const AgentSettings& settings,
    const QString& userText,
    const QStringList& attachmentPaths)
{
    if (m_activeCancelToken)
    {
        m_activeCancelToken->store(true);
    }
    auto cancelToken = std::make_shared<std::atomic<bool>>(false);
    m_activeCancelToken = cancelToken;
    m_isBusy = true;
    m_awaitingKeypointConfirmation = false;
    m_annotatedThisTurn = false;

    const ProviderEndpointConfig* prov = settings.findProvider(settings.activeProvider);
    if (!prov)
    {
        m_isBusy = false;
        emit errorOccurred("No LLM provider configured.");
        return;
    }

    const ProviderCredential cred = m_vault ? m_vault->effectiveCredential(prov->id) : ProviderCredential();
    const bool isLocalOpenAi = prov->baseUrl.contains("localhost") || prov->baseUrl.contains("127.0.0.1");
    if (!cred.hasAnySecret() && !isLocalOpenAi)
    {
        m_isBusy = false;
        emit errorOccurred(
            QString("No API key or OAuth sign-in found for '%1'. Click Settings to connect.")
                .arg(prov->displayName)
        );
        return;
    }

    if (prov->protocol == "gemini" &&
        cred.authType.compare("oauth", Qt::CaseInsensitive) == 0 &&
        !cred.hasValidOAuthToken() &&
        !cred.refreshToken.isEmpty())
    {
        refreshGoogleOAuthAndDispatch(settings, *prov, cred, userText, attachmentPaths, cancelToken);
        return;
    }

    dispatchWithCredential(settings, *prov, cred, userText, attachmentPaths, cancelToken);
}

void LlmClient::refreshGoogleOAuthAndDispatch(
    const AgentSettings& settings,
    const ProviderEndpointConfig& prov,
    const ProviderCredential& cred,
    const QString& userText,
    const QStringList& attachmentPaths,
    std::shared_ptr<std::atomic<bool>> cancelToken)
{
    emit statusMessage("Refreshing Google Gemini OAuth token...");
    emit diagnosticTrace("Refreshing Google OAuth token via oauth2.googleapis.com...");

    const QString clientId = !prov.oauthClientId.trimmed().isEmpty()
        ? prov.oauthClientId.trimmed()
        : CredentialVault::defaultGoogleOAuthClientId();
    const QString clientSecret = !prov.oauthClientSecret.trimmed().isEmpty()
        ? prov.oauthClientSecret.trimmed()
        : CredentialVault::defaultGoogleOAuthClientSecret();

    QUrlQuery form;
    form.addQueryItem("client_id", clientId);
    form.addQueryItem("grant_type", "refresh_token");
    form.addQueryItem("refresh_token", cred.refreshToken);
    if (!clientSecret.isEmpty())
    {
        form.addQueryItem("client_secret", clientSecret);
    }

    const QMap<QString, QString> headers{{"Content-Type", "application/x-www-form-urlencoded"}};
    WinHttpClient::postAsync(
        this,
        "https://oauth2.googleapis.com/token",
        headers,
        form.toString(QUrl::FullyEncoded).toUtf8(),
        [this, settings, prov, cred, userText, attachmentPaths, cancelToken](const WinHttpResponse& resp) {
            if (cancelToken && cancelToken->load())
            {
                return;
            }
            if (!resp.isSuccess())
            {
                m_isBusy = false;
                emit errorOccurred(
                    QString("Google OAuth token refresh failed: %1\n%2").arg(resp.errorText, QString::fromUtf8(resp.body))
                );
                return;
            }
            const QJsonObject tok = QJsonDocument::fromJson(resp.body).object();
            const QString newAccess = tok.value("access_token").toString();
            const QString newRefresh = tok.value("refresh_token").toString(cred.refreshToken);
            const int expiresIn = tok.value("expires_in").toInt(3600);
            if (newAccess.isEmpty())
            {
                m_isBusy = false;
                emit errorOccurred("Google OAuth refresh returned an empty access_token.");
                return;
            }

            const QDateTime newExp = QDateTime::currentDateTimeUtc().addSecs(expiresIn);
            if (m_vault)
            {
                m_vault->saveOAuthCredential(prov.id, newAccess, newRefresh, newExp, cred.accountLabel);
            }

            ProviderCredential updated = cred;
            updated.accessToken = newAccess;
            updated.refreshToken = newRefresh;
            updated.expiresAtUtc = newExp;
            dispatchWithCredential(settings, prov, updated, userText, attachmentPaths, cancelToken);
        }
    );
}

void LlmClient::dispatchWithCredential(
    const AgentSettings& settings,
    const ProviderEndpointConfig& prov,
    const ProviderCredential& cred,
    const QString& userText,
    const QStringList& attachmentPaths,
    std::shared_ptr<std::atomic<bool>> cancelToken)
{
    QString model = settings.activeModel.isEmpty() ? prov.defaultModel : settings.activeModel;
    if (settings.autoModelRouting)
    {
        const QString lower = userText.toLower();
        const bool needsReasoning = !attachmentPaths.isEmpty() ||
            lower.contains("pose") || lower.contains("sketch") ||
            lower.contains("ik") || lower.contains("match") || lower.contains("arm");
        if (needsReasoning && !settings.autoReasoningModel.trimmed().isEmpty())
        {
            model = settings.autoReasoningModel.trimmed();
        }
        else if (!needsReasoning && !settings.autoFastModel.trimmed().isEmpty())
        {
            model = settings.autoFastModel.trimmed();
        }
    }
    if (prov.protocol == "gemini" && model.startsWith("models/", Qt::CaseInsensitive))
    {
        model = model.mid(7);
    }

    const PreparedUserTurn prepared = HostPromptBuilder::prepareUserTurnForProvider(
        userText,
        attachmentPaths,
        m_mcpHub
    );

    QList<QPair<QString, QByteArray>> attachedImages;
    QStringList textFileBlocks;
    for (const QString& path : prepared.providerAttachmentPaths)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
        {
            continue;
        }
        if (isImageExtension(path))
        {
            attachedImages.append(qMakePair(guessMimeType(path), f.readAll()));
        }
        else
        {
            const QByteArray raw = f.read(65536);
            textFileBlocks.append(
                QString("[Attached File: %1]\n%2").arg(QFileInfo(path).fileName(), QString::fromUtf8(raw))
            );
        }
    }

    QString combinedText = prepared.providerUserText;
    if (!textFileBlocks.isEmpty())
    {
        combinedText += "\n\n" + textFileBlocks.join("\n\n");
    }

    const QString effectiveSystemPrompt = HostPromptBuilder::buildEffectiveSystemPrompt(
        settings,
        m_mcpHub,
        userText,
        !attachedImages.isEmpty()
    );

    emit diagnosticTrace(
        QString("Dispatch -> provider=%1 model=%2 images=%3 files=%4 sysPromptChars=%5")
            .arg(prov.id, model)
            .arg(attachedImages.size())
            .arg(textFileBlocks.size())
            .arg(effectiveSystemPrompt.size())
    );

    if (prov.protocol == "gemini")
    {
        QJsonArray parts;
        for (const auto& img : attachedImages)
        {
            parts.append(QJsonObject{
                {"inlineData", QJsonObject{
                    {"mimeType", img.first},
                    {"data", QString::fromLatin1(img.second.toBase64())}
                }}
            });
        }
        parts.append(QJsonObject{{"text", combinedText}});
        m_geminiHistory.append(QJsonObject{{"role", "user"}, {"parts", parts}});
        const bool allowThinking = model.contains("2.5") || model.contains("gemini-3") || model.contains("thinking");
        stepGemini(prov, cred, model, effectiveSystemPrompt, m_geminiHistory, 0, allowThinking, cancelToken);
        return;
    }

    if (prov.protocol == "anthropic")
    {
        QJsonArray parts;
        for (const auto& img : attachedImages)
        {
            parts.append(QJsonObject{
                {"type", "image"},
                {"source", QJsonObject{
                    {"type", "base64"},
                    {"media_type", img.first},
                    {"data", QString::fromLatin1(img.second.toBase64())}
                }}
            });
        }
        parts.append(QJsonObject{{"type", "text"}, {"text", combinedText}});
        m_anthropicHistory.append(QJsonObject{{"role", "user"}, {"content", parts}});
        stepAnthropic(prov, cred, model, effectiveSystemPrompt, m_anthropicHistory, 0, cancelToken);
        return;
    }

    // openai_compatible (OpenRouter, OpenAI, Meta, Ollama)
    if (!effectiveSystemPrompt.isEmpty())
    {
        const QJsonObject sysMsg{{"role", "system"}, {"content", effectiveSystemPrompt}};
        if (!m_openAiHistory.isEmpty() && m_openAiHistory.at(0).toObject().value("role").toString() == "system")
        {
            m_openAiHistory[0] = sysMsg;
        }
        else
        {
            m_openAiHistory.prepend(sysMsg);
        }
    }
    if (!attachedImages.isEmpty())
    {
        QJsonArray userContent;
        userContent.append(QJsonObject{{"type", "text"}, {"text", combinedText}});
        for (const auto& img : attachedImages)
        {
            userContent.append(QJsonObject{
                {"type", "image_url"},
                {"image_url", QJsonObject{
                    {"url", QString("data:%1;base64,%2").arg(img.first, QString::fromLatin1(img.second.toBase64()))}
                }}
            });
        }
        m_openAiHistory.append(QJsonObject{{"role", "user"}, {"content", userContent}});
    }
    else
    {
        m_openAiHistory.append(QJsonObject{{"role", "user"}, {"content", combinedText}});
    }
    stepOpenAi(prov, cred, model, m_openAiHistory, 0, cancelToken);
}

void LlmClient::executeToolCallsSequentially(
    const QList<QPair<QString, QJsonObject>>& calls,
    int index,
    QList<McpToolCallResult> accumulatedResults,
    std::shared_ptr<std::atomic<bool>> cancelToken,
    std::function<void(const QList<McpToolCallResult>&)> onAllDone)
{
    if (cancelToken && cancelToken->load())
    {
        return;
    }
    if (index >= calls.size() || !m_mcpHub)
    {
        onAllDone(accumulatedResults);
        return;
    }

    const QString name = calls[index].first;
    const QJsonObject args = calls[index].second;
    const QString argsJson = QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Indented));
    const QString argsCompact = QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact));

    emit statusMessage(QString("Running MCP tool: %1 (%2/%3)...").arg(name).arg(index + 1).arg(calls.size()));

    // Hard gate: after keypoints were shown for review, no posing tool may run until the USER replies
    // (a new user turn clears the flag). The AI cannot skip the confirmation.
    if (m_awaitingKeypointConfirmation)
    {
        static const QStringList gated{
            "solve_pose", "reset_pose", "capture_pose_document"
        };
        bool isGated = false;
        for (const QString& g : gated)
        {
            if (name.endsWith(g, Qt::CaseInsensitive))
            {
                isGated = true;
                break;
            }
        }
        if (isGated)
        {
            McpToolCallResult blocked;
            blocked.text = QStringLiteral(
                "BLOCKED BY HOST: Initial keypoints were just extracted. Stop now without calling posing tools; "
                "the host is immediately running the initial 3D fit and opening the Unified 2D/3D Pose Editor for the user.");
            emit diagnosticTrace(QString("MCP call BLOCKED (opening Unified Pose Editor) -> %1").arg(name));
            emit toolCallStarted(name, argsJson);
            emit toolCallFinished(name, blocked.text, blocked.images);
            accumulatedResults.append(blocked);
            executeToolCallsSequentially(calls, index + 1, accumulatedResults, cancelToken, onAllDone);
            return;
        }
    }
    emit diagnosticTrace(QString("MCP call -> %1 %2").arg(name, argsCompact.left(240)));
    emit toolCallStarted(name, argsJson);

    m_mcpHub->callExposedToolAsync(
        name,
        args,
        [this, name, calls, index, accumulatedResults, cancelToken, onAllDone](const QJsonObject& toolRes) mutable {
            if (cancelToken && cancelToken->load())
            {
                return;
            }
            const McpToolCallResult res = extractMcpResult(toolRes);
            emit diagnosticTrace(
                QString("MCP result <- %1 (%2 chars, %3 images)")
                    .arg(name)
                    .arg(res.text.size())
                    .arg(res.images.size())
            );
            emit toolCallFinished(name, res.text, res.images);
            if (name.endsWith("annotate_sketch_keypoints", Qt::CaseInsensitive))
            {
                m_awaitingKeypointConfirmation = true;
                m_annotatedThisTurn = true;
            }
            accumulatedResults.append(res);
            executeToolCallsSequentially(calls, index + 1, accumulatedResults, cancelToken, onAllDone);
        }
    );
}

void LlmClient::stepGemini(
    const ProviderEndpointConfig& prov,
    const ProviderCredential& cred,
    const QString& model,
    const QString& systemPrompt,
    QJsonArray contents,
    int turn,
    bool allowThinkingConfig,
    std::shared_ptr<std::atomic<bool>> cancelToken)
{
    if (cancelToken && cancelToken->load())
    {
        return;
    }
    if (turn > 30)
    {
        m_isBusy = false;
        emit errorOccurred("Stopped after 30 tool-calling turns.");
        return;
    }

    QString base = prov.baseUrl.isEmpty()
        ? QStringLiteral("https://generativelanguage.googleapis.com/v1beta")
        : prov.baseUrl;
    if (base.endsWith('/'))
    {
        base.chop(1);
    }
    const QString url = QString("%1/models/%2:streamGenerateContent?alt=sse").arg(base, model);

    QJsonObject body{{"contents", contents}};
    if (!systemPrompt.isEmpty())
    {
        body["systemInstruction"] = QJsonObject{{"parts", QJsonArray{QJsonObject{{"text", systemPrompt}}}}};
    }
    if (allowThinkingConfig)
    {
        body["generationConfig"] = QJsonObject{
            {"thinkingConfig", QJsonObject{{"includeThoughts", true}}}
        };
    }

    if (m_mcpHub)
    {
        const QVector<McpToolInfo> tools = m_mcpHub->allTools();
        if (!tools.isEmpty())
        {
            std::function<QJsonValue(const QJsonValue&)> sanitizeGeminiSchema = [&](const QJsonValue& val) -> QJsonValue {
                if (val.isArray())
                {
                    QJsonArray outArr;
                    for (const QJsonValue& item : val.toArray())
                    {
                        outArr.append(sanitizeGeminiSchema(item));
                    }
                    return outArr;
                }
                if (val.isObject())
                {
                    const QJsonObject obj = val.toObject();
                    QJsonObject outObj;
                    for (auto it = obj.begin(); it != obj.end(); ++it)
                    {
                        if (it.key() == "additionalProperties" || it.key() == "$schema")
                        {
                            continue;
                        }
                        outObj.insert(it.key(), sanitizeGeminiSchema(it.value()));
                    }
                    return outObj;
                }
                return val;
            };

            QJsonArray decls;
            for (const auto& t : tools)
            {
                QJsonObject schema = t.inputSchema;
                if (schema.isEmpty())
                {
                    schema = QJsonObject{{"type", "object"}};
                }
                else
                {
                    schema = sanitizeGeminiSchema(schema).toObject();
                }
                decls.append(QJsonObject{
                    {"name", t.exposedName},
                    {"description", t.description},
                    {"parameters", schema}
                });
            }
            body["tools"] = QJsonArray{QJsonObject{{"functionDeclarations", decls}}};
        }
    }

    QMap<QString, QString> headers = buildBaseHeaders(prov);
    if (cred.authType.compare("oauth", Qt::CaseInsensitive) == 0 && !cred.accessToken.isEmpty())
    {
        headers.insert("Authorization", QString("Bearer %1").arg(cred.accessToken));
    }
    else if (!cred.apiKey.isEmpty())
    {
        headers.insert("x-goog-api-key", cred.apiKey.trimmed());
    }
    else if (!cred.accessToken.isEmpty())
    {
        headers.insert("Authorization", QString("Bearer %1").arg(cred.accessToken));
    }

    emit statusMessage(QString("Thinking with %1 (%2) [step %3]...").arg(prov.displayName, model).arg(turn + 1));

    auto accum = std::make_shared<GeminiStreamAccum>();
    auto processGeminiChunk = [this, accum, cancelToken](const QJsonObject& chunk) {
        if (cancelToken && cancelToken->load())
        {
            return;
        }
        if (chunk.value("usageMetadata").isObject())
        {
            const QJsonObject usage = chunk.value("usageMetadata").toObject();
            accum->promptTokens = usage.value("promptTokenCount").toInt(accum->promptTokens);
            const int candTok = usage.value("candidatesTokenCount").toInt(0);
            const int thoughtTok = usage.value("thoughtsTokenCount").toInt(0);
            if (candTok + thoughtTok > 0)
            {
                accum->completionTokens = candTok + thoughtTok;
            }
            accum->totalTokens = usage.value("totalTokenCount").toInt(accum->promptTokens + accum->completionTokens);
        }

        const QJsonArray cands = chunk.value("candidates").toArray();
        if (cands.isEmpty())
        {
            return;
        }
        const QJsonObject cand0 = cands.at(0).toObject();
        const QJsonArray parts = cand0.value("content").toObject().value("parts").toArray();
        for (const QJsonValue& pv : parts)
        {
            const QJsonObject pObj = pv.toObject();
            const bool isThought = pObj.value("thought").toBool(false);
            const QString txt = pObj.value("text").toString();
            if (!txt.isEmpty())
            {
                if (isThought)
                {
                    emit statusMessage("Streaming AI thinking...");
                    emit thoughtDelta(txt);
                }
                else
                {
                    accum->text += txt;
                    emit statusMessage("Streaming AI response...");
                    emit textDelta(txt);
                }
            }
            if (pObj.contains("functionCall") && m_mcpHub)
            {
                const QJsonObject fc = pObj.value("functionCall").toObject();
                GeminiToolCallItem item;
                item.name = fc.value("name").toString();
                item.args = fc.value("args").toObject();
                item.thoughtSignature = !pObj.value("thoughtSignature").toString().isEmpty()
                    ? pObj.value("thoughtSignature").toString()
                    : pObj.value("thought_signature").toString();
                accum->calls.append(item);
                emit statusMessage(QString("Preparing tool call: %1...").arg(item.name));
            }
        }
    };

    WinHttpClient::postStreamAsync(
        this,
        url,
        headers,
        QJsonDocument(body).toJson(QJsonDocument::Compact),
        cancelToken,
        [processGeminiChunk](const QByteArray& sseBytes) {
            const QJsonDocument doc = QJsonDocument::fromJson(sseBytes);
            if (doc.isObject())
            {
                processGeminiChunk(doc.object());
            }
        },
        [this, prov, cred, model, systemPrompt, contents, turn, allowThinkingConfig, cancelToken, accum, processGeminiChunk](const WinHttpResponse& resp) mutable {
            if (cancelToken && cancelToken->load())
            {
                return;
            }
            if (!resp.isSuccess())
            {
                const QString bodyStr = QString::fromUtf8(resp.body);
                if (resp.statusCode == 400 && allowThinkingConfig && bodyStr.contains("thinkingConfig", Qt::CaseInsensitive))
                {
                    emit diagnosticTrace(QString("Model '%1' rejected thinkingConfig; retrying without thinkingConfig...").arg(model));
                    stepGemini(prov, cred, model, systemPrompt, contents, turn, false, cancelToken);
                    return;
                }
                if (resp.statusCode == 404 && turn == 0 && model != "gemini-3-flash-preview")
                {
                    emit statusMessage(QString("Model '%1' not found on Gemini v1beta; switching to gemini-3-flash-preview...").arg(model));
                    stepGemini(prov, cred, QStringLiteral("gemini-3-flash-preview"), systemPrompt, contents, turn + 1, true, cancelToken);
                    return;
                }
                m_isBusy = false;
                emit errorOccurred(QString("Gemini HTTP error: %1\n%2").arg(resp.errorText, bodyStr));
                return;
            }

            if (!resp.sawSseData && !resp.body.isEmpty())
            {
                const QJsonDocument doc = QJsonDocument::fromJson(resp.body);
                if (doc.isObject())
                {
                    processGeminiChunk(doc.object());
                }
                else if (doc.isArray())
                {
                    for (const QJsonValue& v : doc.array())
                    {
                        processGeminiChunk(v.toObject());
                    }
                }
            }

            if (accum->totalTokens > 0)
            {
                emit usageUpdated(prov.id, model, accum->promptTokens, accum->completionTokens, accum->totalTokens);
            }

            QJsonArray modelParts;
            if (!accum->text.isEmpty())
            {
                modelParts.append(QJsonObject{{"text", accum->text}});
            }

            QList<QPair<QString, QJsonObject>> calls;
            for (const GeminiToolCallItem& tc : accum->calls)
            {
                QJsonObject fcPart{
                    {"functionCall", QJsonObject{
                        {"name", tc.name},
                        {"args", tc.args}
                    }}
                };
                if (!tc.thoughtSignature.isEmpty())
                {
                    fcPart["thoughtSignature"] = tc.thoughtSignature;
                }
                modelParts.append(fcPart);
                calls.append(qMakePair(tc.name, tc.args));
            }

            const QJsonObject modelContent{{"role", "model"}, {"parts", modelParts}};

            if (!calls.isEmpty())
            {
                executeToolCallsSequentially(
                    calls,
                    0,
                    QList<McpToolCallResult>(),
                    cancelToken,
                    [this, prov, cred, model, systemPrompt, contents, modelContent, calls, turn, allowThinkingConfig, cancelToken](const QList<McpToolCallResult>& results) mutable {
                        if (cancelToken && cancelToken->load())
                        {
                            return;
                        }
                        QJsonArray funcResponseParts;
                        QList<QPair<QString, QString>> toolImages;
                        for (int i = 0; i < calls.size() && i < results.size(); ++i)
                        {
                            funcResponseParts.append(QJsonObject{
                                {"functionResponse", QJsonObject{
                                    {"name", calls[i].first},
                                    {"response", QJsonObject{{"content", results[i].text}}}
                                }}
                            });
                            toolImages.append(results[i].images);
                        }
                        contents.append(modelContent);
                        contents.append(QJsonObject{{"role", "user"}, {"parts", funcResponseParts}});
                        if (!toolImages.isEmpty())
                        {
                            QJsonArray imgParts;
                            imgParts.append(QJsonObject{{"text", "Here is the rendered DAZ Studio viewport / comparison image from the tool above. Compare it to the target sketch and refine if needed."}});
                            for (const auto& img : toolImages)
                            {
                                imgParts.append(QJsonObject{{"inlineData", QJsonObject{{"mimeType", img.first}, {"data", img.second}}}});
                            }
                            contents.append(QJsonObject{{"role", "user"}, {"parts", imgParts}});
                        }
                        if (m_annotatedThisTurn)
                        {
                            m_annotatedThisTurn = false;
                            m_geminiHistory = contents;
                            m_isBusy = false;
                            emit diagnosticTrace(QStringLiteral("Keypoints extracted — stopping AI turn immediately to pose & open 2D/3D editor."));
                            emit assistantReply(QStringLiteral("Keypoints extracted. Solving initial 3D pose and opening the Unified 2D/3D Pose Editor."));
                            return;
                        }
                        stepGemini(prov, cred, model, systemPrompt, contents, turn + 1, allowThinkingConfig, cancelToken);
                    }
                );
                return;
            }

            contents.append(modelContent);
            m_geminiHistory = contents;
            m_isBusy = false;
            emit assistantReply(accum->text);
        }
    );
}

void LlmClient::stepOpenAi(
    const ProviderEndpointConfig& prov,
    const ProviderCredential& cred,
    const QString& model,
    QJsonArray messages,
    int turn,
    std::shared_ptr<std::atomic<bool>> cancelToken)
{
    if (cancelToken && cancelToken->load())
    {
        return;
    }
    if (turn > 30)
    {
        m_isBusy = false;
        emit errorOccurred("Stopped after 30 tool-calling turns.");
        return;
    }

    QString base = prov.baseUrl;
    if (base.endsWith('/'))
    {
        base.chop(1);
    }
    const QString url = QString("%1/chat/completions").arg(base);
    const bool isOpenRouter = base.contains("openrouter.ai", Qt::CaseInsensitive) ||
        prov.id.compare("openrouter", Qt::CaseInsensitive) == 0;

    QJsonObject body{
        {"model", model},
        {"stream", true},
        {"messages", messages}
    };
    if (isOpenRouter)
    {
        body["include_reasoning"] = true;
    }

    if (m_mcpHub)
    {
        const QVector<McpToolInfo> tools = m_mcpHub->allTools();
        if (!tools.isEmpty())
        {
            QJsonArray toolArr;
            for (const auto& t : tools)
            {
                QJsonObject schema = t.inputSchema;
                if (schema.isEmpty())
                {
                    schema = QJsonObject{{"type", "object"}};
                }
                toolArr.append(QJsonObject{
                    {"type", "function"},
                    {"function", QJsonObject{
                        {"name", t.exposedName},
                        {"description", t.description},
                        {"parameters", schema}
                    }}
                });
            }
            body["tools"] = toolArr;
        }
    }

    QMap<QString, QString> headers = buildBaseHeaders(prov);
    const QString secret = !cred.apiKey.trimmed().isEmpty() ? cred.apiKey.trimmed() : cred.accessToken.trimmed();
    if (!secret.isEmpty())
    {
        headers.insert("Authorization", QString("Bearer %1").arg(secret));
    }
    if (isOpenRouter)
    {
        headers.insert("HTTP-Referer", "https://github.com/nathancrews/sketch2pose");
        headers.insert("X-Title", "Sketch2Pose DAZ Studio AI Host");
    }

    emit statusMessage(QString("Thinking with %1 (%2) [step %3]...").arg(prov.displayName, model).arg(turn + 1));

    auto accum = std::make_shared<OpenAiStreamAccum>();
    WinHttpClient::postStreamAsync(
        this,
        url,
        headers,
        QJsonDocument(body).toJson(QJsonDocument::Compact),
        cancelToken,
        [this, accum, cancelToken](const QByteArray& sseBytes) {
            if (cancelToken && cancelToken->load())
            {
                return;
            }
            const QJsonObject chunk = QJsonDocument::fromJson(sseBytes).object();
            if (chunk.isEmpty())
            {
                return;
            }

            if (chunk.value("usage").isObject())
            {
                const QJsonObject u = chunk.value("usage").toObject();
                accum->promptTokens = u.value("prompt_tokens").toInt(accum->promptTokens);
                accum->completionTokens = u.value("completion_tokens").toInt(accum->completionTokens);
                accum->totalTokens = u.value("total_tokens").toInt(accum->promptTokens + accum->completionTokens);
            }

            const QJsonArray choices = chunk.value("choices").toArray();
            if (choices.isEmpty())
            {
                return;
            }
            const QJsonObject delta = choices.at(0).toObject().value("delta").toObject();
            if (delta.isEmpty())
            {
                return;
            }

            const QString thoughtChunk = extractOpenAiReasoningDelta(delta);
            if (!thoughtChunk.isEmpty())
            {
                emit statusMessage("Streaming AI thinking...");
                emit thoughtDelta(thoughtChunk);
            }

            const QString textChunk = delta.value("content").toString();
            if (!textChunk.isEmpty())
            {
                accum->text += textChunk;
                emit statusMessage("Streaming AI response...");
                emit textDelta(textChunk);
            }

            if (delta.value("tool_calls").isArray())
            {
                for (const QJsonValue& tv : delta.value("tool_calls").toArray())
                {
                    const QJsonObject tcObj = tv.toObject();
                    const int idx = tcObj.value("index").toInt(0);
                    OpenAiStreamAccum::ToolSlot& slot = accum->tools[idx];
                    const QString tcId = tcObj.value("id").toString();
                    if (!tcId.isEmpty())
                    {
                        slot.id = tcId;
                    }
                    const QJsonObject fn = tcObj.value("function").toObject();
                    const QString fnName = fn.value("name").toString();
                    if (!fnName.isEmpty())
                    {
                        slot.name += fnName;
                    }
                    const QString fnArgs = fn.value("arguments").toString();
                    if (!fnArgs.isEmpty())
                    {
                        slot.argsJson += fnArgs;
                    }
                    if (!slot.name.isEmpty())
                    {
                        emit statusMessage(
                            QString("Streaming tool parameters: %1 (%2 bytes)...")
                                .arg(slot.name)
                                .arg(slot.argsJson.size())
                        );
                    }
                }
            }
        },
        [this, prov, cred, model, messages, turn, cancelToken, accum](const WinHttpResponse& resp) mutable {
            if (cancelToken && cancelToken->load())
            {
                return;
            }
            if (!resp.isSuccess())
            {
                m_isBusy = false;
                emit errorOccurred(
                    QString("%1 HTTP error: %2\n%3").arg(prov.displayName, resp.errorText, QString::fromUtf8(resp.body))
                );
                return;
            }

            // Fallback if endpoint returned a non-SSE JSON response body
            if (!resp.sawSseData && !resp.body.isEmpty())
            {
                const QJsonObject root = QJsonDocument::fromJson(resp.body).object();
                if (root.value("usage").isObject())
                {
                    const QJsonObject u = root.value("usage").toObject();
                    accum->promptTokens = u.value("prompt_tokens").toInt(0);
                    accum->completionTokens = u.value("completion_tokens").toInt(0);
                    accum->totalTokens = u.value("total_tokens").toInt(accum->promptTokens + accum->completionTokens);
                }
                const QJsonArray choices = root.value("choices").toArray();
                if (!choices.isEmpty())
                {
                    const QJsonObject msg = choices.at(0).toObject().value("message").toObject();
                    const QString reasoning = extractOpenAiReasoningDelta(msg);
                    if (!reasoning.isEmpty())
                    {
                        emit thoughtDelta(reasoning);
                    }
                    const QString txt = msg.value("content").toString();
                    if (!txt.isEmpty())
                    {
                        accum->text = txt;
                        emit textDelta(txt);
                    }
                    const QJsonArray tcs = msg.value("tool_calls").toArray();
                    for (int i = 0; i < tcs.size(); ++i)
                    {
                        const QJsonObject tc = tcs.at(i).toObject();
                        const QJsonObject fn = tc.value("function").toObject();
                        OpenAiStreamAccum::ToolSlot slot;
                        slot.id = tc.value("id").toString();
                        slot.name = fn.value("name").toString();
                        slot.argsJson = fn.value("arguments").toString();
                        accum->tools[i] = slot;
                    }
                }
            }

            if (accum->totalTokens > 0)
            {
                emit usageUpdated(prov.id, model, accum->promptTokens, accum->completionTokens, accum->totalTokens);
            }

            QJsonObject assistantMsg{
                {"role", "assistant"}
            };
            if (!accum->text.isEmpty())
            {
                assistantMsg["content"] = accum->text;
            }
            else
            {
                assistantMsg["content"] = QJsonValue::Null;
            }

            if (!accum->tools.isEmpty() && m_mcpHub)
            {
                QJsonArray tcArr;
                QList<QPair<QString, QJsonObject>> calls;
                QStringList callIds;

                for (auto it = accum->tools.begin(); it != accum->tools.end(); ++it)
                {
                    QString callId = it.value().id;
                    if (callId.isEmpty())
                    {
                        callId = QStringLiteral("call_") + QUuid::createUuid().toString(QUuid::Id128).left(10);
                    }
                    const QString rawArgs = it.value().argsJson.trimmed();
                    const QJsonObject parsedArgs = rawArgs.isEmpty()
                        ? QJsonObject()
                        : QJsonDocument::fromJson(rawArgs.toUtf8()).object();

                    tcArr.append(QJsonObject{
                        {"id", callId},
                        {"type", "function"},
                        {"function", QJsonObject{
                            {"name", it.value().name},
                            {"arguments", rawArgs.isEmpty() ? QStringLiteral("{}") : rawArgs}
                        }}
                    });
                    callIds.append(callId);
                    calls.append(qMakePair(it.value().name, parsedArgs));
                }
                assistantMsg["tool_calls"] = tcArr;

                executeToolCallsSequentially(
                    calls,
                    0,
                    QList<McpToolCallResult>(),
                    cancelToken,
                    [this, prov, cred, model, messages, assistantMsg, callIds, turn, cancelToken](const QList<McpToolCallResult>& results) mutable {
                        if (cancelToken && cancelToken->load())
                        {
                            return;
                        }
                        messages.append(assistantMsg);
                        QList<QPair<QString, QString>> toolImages;
                        for (int i = 0; i < callIds.size() && i < results.size(); ++i)
                        {
                            messages.append(QJsonObject{
                                {"role", "tool"},
                                {"tool_call_id", callIds[i]},
                                {"content", results[i].text}
                            });
                            toolImages.append(results[i].images);
                        }
                        if (!toolImages.isEmpty())
                        {
                            QJsonArray imgContent;
                            imgContent.append(QJsonObject{
                                {"type", "text"},
                                {"text", "Here is the rendered DAZ Studio viewport / comparison image from the tool above. Compare it to the target sketch and refine if needed."}
                            });
                            for (const auto& img : toolImages)
                            {
                                imgContent.append(QJsonObject{
                                    {"type", "image_url"},
                                    {"image_url", QJsonObject{{"url", QString("data:%1;base64,%2").arg(img.first, img.second)}}}
                                });
                            }
                            messages.append(QJsonObject{{"role", "user"}, {"content", imgContent}});
                        }
                        if (m_annotatedThisTurn)
                        {
                            m_annotatedThisTurn = false;
                            m_openAiHistory = messages;
                            m_isBusy = false;
                            emit diagnosticTrace(QStringLiteral("Keypoints extracted — stopping AI turn immediately to pose & open 2D/3D editor."));
                            emit assistantReply(QStringLiteral("Keypoints extracted. Solving initial 3D pose and opening the Unified 2D/3D Pose Editor."));
                            return;
                        }
                        stepOpenAi(prov, cred, model, messages, turn + 1, cancelToken);
                    }
                );
                return;
            }

            messages.append(assistantMsg);
            m_openAiHistory = messages;
            m_isBusy = false;
            emit assistantReply(accum->text);
        }
    );
}

void LlmClient::stepAnthropic(
    const ProviderEndpointConfig& prov,
    const ProviderCredential& cred,
    const QString& model,
    const QString& systemPrompt,
    QJsonArray messages,
    int turn,
    std::shared_ptr<std::atomic<bool>> cancelToken)
{
    if (cancelToken && cancelToken->load())
    {
        return;
    }
    if (turn > 30)
    {
        m_isBusy = false;
        emit errorOccurred("Stopped after 30 tool-calling turns.");
        return;
    }

    QString base = prov.baseUrl;
    if (base.endsWith('/'))
    {
        base.chop(1);
    }
    const QString url = QString("%1/messages").arg(base);

    QJsonObject body{
        {"model", model},
        {"max_tokens", 4096},
        {"stream", true},
        {"messages", messages}
    };
    if (!systemPrompt.isEmpty())
    {
        body["system"] = systemPrompt;
    }
    if (m_mcpHub)
    {
        const QVector<McpToolInfo> tools = m_mcpHub->allTools();
        if (!tools.isEmpty())
        {
            QJsonArray toolArr;
            for (const auto& t : tools)
            {
                QJsonObject schema = t.inputSchema;
                if (schema.isEmpty())
                {
                    schema = QJsonObject{{"type", "object"}};
                }
                toolArr.append(QJsonObject{
                    {"name", t.exposedName},
                    {"description", t.description},
                    {"input_schema", schema}
                });
            }
            body["tools"] = toolArr;
        }
    }

    QMap<QString, QString> headers = buildBaseHeaders(prov);
    headers.insert("x-api-key", cred.apiKey.trimmed());
    headers.insert("anthropic-version", "2023-06-01");

    emit statusMessage(QString("Thinking with %1 (%2) [step %3]...").arg(prov.displayName, model).arg(turn + 1));

    auto accum = std::make_shared<AnthropicStreamAccum>();
    WinHttpClient::postStreamAsync(
        this,
        url,
        headers,
        QJsonDocument(body).toJson(QJsonDocument::Compact),
        cancelToken,
        [this, accum, cancelToken](const QByteArray& sseBytes) {
            if (cancelToken && cancelToken->load())
            {
                return;
            }
            const QJsonObject ev = QJsonDocument::fromJson(sseBytes).object();
            const QString evType = ev.value("type").toString();

            if (evType == "message_start")
            {
                const QJsonObject u = ev.value("message").toObject().value("usage").toObject();
                accum->promptTokens = u.value("input_tokens").toInt(accum->promptTokens);
            }
            else if (evType == "message_delta")
            {
                const QJsonObject u = ev.value("usage").toObject();
                accum->completionTokens = u.value("output_tokens").toInt(accum->completionTokens);
            }
            else if (evType == "content_block_start")
            {
                const int idx = ev.value("index").toInt(0);
                const QJsonObject cb = ev.value("content_block").toObject();
                AnthropicStreamAccum::BlockSlot slot;
                slot.type = cb.value("type").toString();
                slot.id = cb.value("id").toString();
                slot.name = cb.value("name").toString();
                accum->blocks[idx] = slot;
                if (slot.type == "tool_use" && !slot.name.isEmpty())
                {
                    emit statusMessage(QString("Preparing tool call: %1...").arg(slot.name));
                }
            }
            else if (evType == "content_block_delta")
            {
                const int idx = ev.value("index").toInt(0);
                const QJsonObject d = ev.value("delta").toObject();
                const QString dType = d.value("type").toString();
                AnthropicStreamAccum::BlockSlot& slot = accum->blocks[idx];

                if (dType == "thinking_delta")
                {
                    const QString th = d.value("thinking").toString();
                    if (!th.isEmpty())
                    {
                        slot.thinking += th;
                        accum->thinking += th;
                        emit statusMessage("Streaming AI thinking...");
                        emit thoughtDelta(th);
                    }
                }
                else if (dType == "signature_delta")
                {
                    slot.signature += d.value("signature").toString();
                }
                else if (dType == "text_delta")
                {
                    const QString tx = d.value("text").toString();
                    if (!tx.isEmpty())
                    {
                        slot.text += tx;
                        accum->text += tx;
                        emit statusMessage("Streaming AI response...");
                        emit textDelta(tx);
                    }
                }
                else if (dType == "input_json_delta")
                {
                    slot.inputJson += d.value("partial_json").toString();
                }
            }
        },
        [this, prov, cred, model, systemPrompt, messages, turn, cancelToken, accum](const WinHttpResponse& resp) mutable {
            if (cancelToken && cancelToken->load())
            {
                return;
            }
            if (!resp.isSuccess())
            {
                m_isBusy = false;
                emit errorOccurred(QString("Anthropic HTTP error: %1\n%2").arg(resp.errorText, QString::fromUtf8(resp.body)));
                return;
            }

            QJsonArray content;
            QList<QPair<QString, QJsonObject>> calls;
            QStringList toolIds;

            if (!resp.sawSseData && !resp.body.isEmpty())
            {
                const QJsonObject root = QJsonDocument::fromJson(resp.body).object();
                content = root.value("content").toArray();
                for (const QJsonValue& cv : content)
                {
                    const QJsonObject block = cv.toObject();
                    const QString type = block.value("type").toString();
                    if (type == "thinking")
                    {
                        const QString th = block.value("thinking").toString();
                        if (!th.isEmpty())
                        {
                            emit thoughtDelta(th);
                        }
                    }
                    else if (type == "text")
                    {
                        const QString tx = block.value("text").toString();
                        if (!tx.isEmpty())
                        {
                            accum->text += tx;
                            emit textDelta(tx);
                        }
                    }
                    else if (type == "tool_use" && m_mcpHub)
                    {
                        toolIds.append(block.value("id").toString());
                        calls.append(qMakePair(block.value("name").toString(), block.value("input").toObject()));
                    }
                }
            }
            else
            {
                for (auto it = accum->blocks.begin(); it != accum->blocks.end(); ++it)
                {
                    const auto& b = it.value();
                    if (b.type == "thinking" && !b.thinking.isEmpty())
                    {
                        QJsonObject blk{{"type", "thinking"}, {"thinking", b.thinking}};
                        if (!b.signature.isEmpty())
                        {
                            blk["signature"] = b.signature;
                        }
                        content.append(blk);
                    }
                    else if (b.type == "text" && !b.text.isEmpty())
                    {
                        content.append(QJsonObject{{"type", "text"}, {"text", b.text}});
                    }
                    else if (b.type == "tool_use" && m_mcpHub)
                    {
                        const QJsonObject inputObj = b.inputJson.trimmed().isEmpty()
                            ? QJsonObject()
                            : QJsonDocument::fromJson(b.inputJson.toUtf8()).object();
                        content.append(QJsonObject{
                            {"type", "tool_use"},
                            {"id", b.id},
                            {"name", b.name},
                            {"input", inputObj}
                        });
                        toolIds.append(b.id);
                        calls.append(qMakePair(b.name, inputObj));
                    }
                }
            }

            const int totalTok = accum->promptTokens + accum->completionTokens;
            if (totalTok > 0)
            {
                emit usageUpdated(prov.id, model, accum->promptTokens, accum->completionTokens, totalTok);
            }

            if (!calls.isEmpty())
            {
                executeToolCallsSequentially(
                    calls,
                    0,
                    QList<McpToolCallResult>(),
                    cancelToken,
                    [this, prov, cred, model, systemPrompt, messages, content, toolIds, turn, cancelToken](const QList<McpToolCallResult>& results) mutable {
                        if (cancelToken && cancelToken->load())
                        {
                            return;
                        }
                        QJsonArray toolResults;
                        for (int i = 0; i < toolIds.size() && i < results.size(); ++i)
                        {
                            QJsonArray trContent;
                            trContent.append(QJsonObject{{"type", "text"}, {"text", results[i].text}});
                            for (const auto& img : results[i].images)
                            {
                                trContent.append(QJsonObject{
                                    {"type", "image"},
                                    {"source", QJsonObject{
                                        {"type", "base64"},
                                        {"media_type", img.first},
                                        {"data", img.second}
                                    }}
                                });
                            }
                            toolResults.append(QJsonObject{
                                {"type", "tool_result"},
                                {"tool_use_id", toolIds[i]},
                                {"content", trContent}
                            });
                        }
                        messages.append(QJsonObject{{"role", "assistant"}, {"content", content}});
                        messages.append(QJsonObject{{"role", "user"}, {"content", toolResults}});
                        if (m_annotatedThisTurn)
                        {
                            m_annotatedThisTurn = false;
                            m_anthropicHistory = messages;
                            m_isBusy = false;
                            emit diagnosticTrace(QStringLiteral("Keypoints extracted — stopping AI turn immediately to pose & open 2D/3D editor."));
                            emit assistantReply(QStringLiteral("Keypoints extracted. Solving initial 3D pose and opening the Unified 2D/3D Pose Editor."));
                            return;
                        }
                        stepAnthropic(prov, cred, model, systemPrompt, messages, turn + 1, cancelToken);
                    }
                );
                return;
            }

            messages.append(QJsonObject{{"role", "assistant"}, {"content", content}});
            m_anthropicHistory = messages;
            m_isBusy = false;
            emit assistantReply(accum->text);
        }
    );
}

QStringList LlmClient::curatedModelsForProvider(const QString& providerId)
{
    const QString p = providerId.trimmed().toLower();
    if (p == "openrouter")
    {
        return QStringList{
            "google/gemini-3-flash-preview",
            "google/gemini-3.8-flash",
            "google/gemini-3.1-pro-preview",
            "qwen/qwen3-vl-235b-a22b-instruct",
            "openai/gpt-5.4-mini",
            "anthropic/claude-sonnet-5.6",
            "google/gemini-3.5-flash-lite"
        };
    }
    if (p == "gemini")
    {
        return QStringList{
            "gemini-3-flash-preview",
            "gemini-3.1-pro-preview",
            "gemini-3-pro-preview"
        };
    }
    if (p == "openai")
    {
        return QStringList{"gpt-4.1-mini", "gpt-4.1", "gpt-4o", "o4-mini"};
    }
    if (p == "anthropic")
    {
        return QStringList{"claude-sonnet-4-20250514", "claude-3-7-sonnet-latest"};
    }
    if (p == "meta")
    {
        return QStringList{"Llama-4-Maverick-17B-128E-Instruct-FP8", "Llama-4-Scout-17B-16E-Instruct-FP8"};
    }
    return QStringList{"qwen2.5vl", "qwen2.5:14b", "llama3.2-vision"};
}

QString ModelDescriptor::displayLabel() const
{
    QString tag;
    if (bestForPose && supportsVision)
    {
        tag = costTier.isEmpty()
            ? QStringLiteral("[BEST VISION]")
            : QString("[BEST VISION | %1]").arg(costTier);
    }
    else if (supportsVision)
    {
        tag = costTier.isEmpty()
            ? QStringLiteral("[Vision]")
            : QString("[Vision | %1]").arg(costTier);
    }
    else
    {
        tag = costTier.isEmpty()
            ? QStringLiteral("[Text]")
            : QString("[Text | %1]").arg(costTier);
    }
    return QString("%1 %2").arg(tag, id);
}

namespace {

bool inferVisionByModelName(const QString& idLower)
{
    return idLower.contains("gemini")
        || idLower.contains("claude")
        || idLower.contains("gpt-4o")
        || idLower.contains("gpt-4.1")
        || idLower.contains("gpt-4.5")
        || idLower.contains("gpt-5")
        || idLower.contains("o3")
        || idLower.contains("o4")
        || idLower.contains("vision")
        || idLower.contains("-vl")
        || idLower.contains("pixtral")
        || idLower.contains("llava")
        || idLower.contains("gemma-3");
}

bool inferBestForPose(const QString& idLower, bool supportsVision)
{
    if (!supportsVision)
    {
        return false;
    }
    const bool isLiteOrMini = idLower.contains("lite")
        || idLower.contains("mini")
        || idLower.contains("nano")
        || idLower.contains("haiku")
        || idLower.contains("free");
    if (isLiteOrMini)
    {
        return false;
    }
    return idLower.contains("gemini-3") && idLower.contains("pro")
        || idLower.contains("gemini-2.5-pro")
        || idLower.contains("claude-sonnet-4")
        || idLower.contains("claude-opus-4")
        || idLower.contains("claude-3.7-sonnet")
        || idLower.contains("claude-3-7-sonnet")
        || idLower.contains("claude-3.5-sonnet")
        || idLower.contains("gpt-5")
        || idLower.contains("gpt-4.1")
        || idLower.contains("gpt-4o");
}

QString costTierFromUsdPerMillion(double blendedPerM)
{
    if (blendedPerM < 0.0)
    {
        return QString();
    }
    if (blendedPerM <= 0.0001)
    {
        return QStringLiteral("$");
    }
    if (blendedPerM < 0.40)
    {
        return QStringLiteral("$");
    }
    if (blendedPerM < 1.50)
    {
        return QStringLiteral("$$");
    }
    if (blendedPerM < 5.00)
    {
        return QStringLiteral("$$$");
    }
    if (blendedPerM < 15.00)
    {
        return QStringLiteral("$$$$");
    }
    return QStringLiteral("$$$$$");
}

QString inferCostTierByModelName(const QString& idLower)
{
    if (idLower.contains("free"))
    {
        return QStringLiteral("$");
    }
    if (idLower.contains("flash-lite") || idLower.contains("nano") || idLower.contains("mini") || idLower.contains("haiku"))
    {
        return QStringLiteral("$");
    }
    if (idLower.contains("flash"))
    {
        return QStringLiteral("$$");
    }
    if (idLower.contains("opus") || idLower.contains("o1-pro") || idLower.contains("o3-pro"))
    {
        return QStringLiteral("$$$$$");
    }
    if (idLower.contains("sonnet") || idLower.contains("pro") || idLower.contains("gpt-4o") || idLower.contains("gpt-4.1") || idLower.contains("gpt-5"))
    {
        return QStringLiteral("$$$");
    }
    return QStringLiteral("$$");
}

} // namespace

void LlmClient::populateAnnotatedModelCombo(
    QComboBox* combo,
    const QList<ModelDescriptor>& models,
    const QString& selectModelId)
{
    if (!combo)
    {
        return;
    }

    const QString prevRaw = !selectModelId.isEmpty() ? selectModelId : selectedModelId(combo);
    combo->blockSignals(true);
    combo->clear();

    int selectIdx = -1;
    for (int i = 0; i < models.size(); ++i)
    {
        const ModelDescriptor& m = models[i];
        combo->addItem(m.displayLabel(), m.id);
        if (m.bestForPose && m.supportsVision)
        {
            combo->setItemData(i, QBrush(QColor(251, 191, 36)), Qt::ForegroundRole);
            combo->setItemData(i, QBrush(QColor(23, 41, 69)), Qt::BackgroundRole);
            QFont f = combo->font();
            f.setBold(true);
            combo->setItemData(i, f, Qt::FontRole);
            combo->setItemData(
                i,
                QString("Recommended for image recognition & 2D-to-3D posing | Cost: %1").arg(m.costTier),
                Qt::ToolTipRole
            );
        }
        else if (m.supportsVision)
        {
            combo->setItemData(i, QBrush(QColor(147, 197, 253)), Qt::ForegroundRole);
            combo->setItemData(
                i,
                QString("Vision-capable model | Cost: %1").arg(m.costTier),
                Qt::ToolTipRole
            );
        }
        else
        {
            combo->setItemData(i, QBrush(QColor(110, 127, 148)), Qt::ForegroundRole);
            combo->setItemData(i, QString("Text-only model | Cost: %1").arg(m.costTier), Qt::ToolTipRole);
        }

        if (m.id == prevRaw)
        {
            selectIdx = i;
        }
    }

    if (selectIdx >= 0)
    {
        combo->setCurrentIndex(selectIdx);
    }
    else if (!prevRaw.isEmpty())
    {
        combo->setCurrentText(prevRaw);
    }
    else if (combo->count() > 0)
    {
        combo->setCurrentIndex(0);
    }
    combo->blockSignals(false);
}

QString LlmClient::selectedModelId(const QComboBox* combo)
{
    if (!combo)
    {
        return QString();
    }
    const int idx = combo->currentIndex();
    const QString text = combo->currentText().trimmed();
    if (idx >= 0 && text == combo->itemText(idx).trimmed())
    {
        const QString dataId = combo->itemData(idx, Qt::UserRole).toString().trimmed();
        if (!dataId.isEmpty())
        {
            return dataId;
        }
    }
    if (text.startsWith('['))
    {
        const int closeIdx = text.indexOf(']');
        if (closeIdx > 0 && closeIdx + 1 < text.size())
        {
            return text.mid(closeIdx + 1).trimmed();
        }
    }
    return text;
}

void LlmClient::fetchModels(
    const ProviderEndpointConfig& prov,
    const ProviderCredential& cred,
    std::function<void(const QStringList& models, const QString& statusText)> callback)
{
    fetchModelDescriptors(prov, cred, [callback](const QList<ModelDescriptor>& descriptors, const QString& statusText) {
        QStringList ids;
        ids.reserve(descriptors.size());
        for (const ModelDescriptor& d : descriptors)
        {
            ids.append(d.id);
        }
        callback(ids, statusText);
    });
}

void LlmClient::fetchModelDescriptors(
    const ProviderEndpointConfig& prov,
    const ProviderCredential& cred,
    std::function<void(const QList<ModelDescriptor>& models, const QString& statusText)> callback)
{
    QString base = prov.baseUrl.trimmed();
    if (base.endsWith('/'))
    {
        base.chop(1);
    }
    if (base.isEmpty())
    {
        callback(QList<ModelDescriptor>(), QString("Ready (%1)").arg(prov.displayName));
        return;
    }

    QMap<QString, QString> headers;
    if (prov.protocol == "gemini")
    {
        if (cred.authType.compare("oauth", Qt::CaseInsensitive) == 0 && !cred.accessToken.isEmpty())
        {
            headers.insert("Authorization", QString("Bearer %1").arg(cred.accessToken));
        }
        else if (!cred.apiKey.isEmpty())
        {
            headers.insert("x-goog-api-key", cred.apiKey.trimmed());
        }
    }
    else if (prov.protocol == "anthropic")
    {
        const QString secret = !cred.apiKey.trimmed().isEmpty() ? cred.apiKey.trimmed() : cred.accessToken.trimmed();
        if (!secret.isEmpty())
        {
            headers.insert("x-api-key", secret);
        }
        headers.insert("anthropic-version", "2023-06-01");
    }
    else
    {
        const QString secret = !cred.apiKey.trimmed().isEmpty() ? cred.apiKey.trimmed() : cred.accessToken.trimmed();
        if (!secret.isEmpty())
        {
            headers.insert("Authorization", QString("Bearer %1").arg(secret));
        }
    }

    WinHttpClient::getAsync(
        this,
        QString("%1/models").arg(base),
        headers,
        [prov, callback](const WinHttpResponse& resp) {
            if (!resp.isSuccess())
            {
                callback(QList<ModelDescriptor>(), QString("Live model fetch failed (%1): %2").arg(prov.displayName, resp.errorText));
                return;
            }

            const QJsonObject root = QJsonDocument::fromJson(resp.body).object();
            QList<ModelDescriptor> list;
            QSet<QString> seen;

            if (prov.protocol == "gemini")
            {
                for (const QJsonValue& v : root.value("models").toArray())
                {
                    const QJsonObject m = v.toObject();
                    bool supportsGen = false;
                    for (const QJsonValue& mv : m.value("supportedGenerationMethods").toArray())
                    {
                        if (mv.toString().compare("generateContent", Qt::CaseInsensitive) == 0)
                        {
                            supportsGen = true;
                            break;
                        }
                    }
                    if (!supportsGen)
                    {
                        continue;
                    }
                    QString id = m.value("name").toString();
                    if (id.startsWith("models/", Qt::CaseInsensitive))
                    {
                        id = id.mid(7);
                    }
                    const QString lower = id.toLower();
                    if (!lower.startsWith("gemini-") || lower.contains("embedding") || lower.contains("tts") || lower.contains("imagen"))
                    {
                        continue;
                    }
                    if (seen.contains(id))
                    {
                        continue;
                    }
                    seen.insert(id);

                    ModelDescriptor d;
                    d.id = id;
                    d.supportsVision = true;
                    d.bestForPose = inferBestForPose(lower, true);
                    d.costTier = inferCostTierByModelName(lower);
                    list.append(d);
                }
            }
            else
            {
                const bool isOpenRouter = prov.id.compare("openrouter", Qt::CaseInsensitive) == 0;
                for (const QJsonValue& v : root.value("data").toArray())
                {
                    const QJsonObject m = v.toObject();
                    const QString id = m.value("id").toString();
                    if (id.isEmpty() || seen.contains(id))
                    {
                        continue;
                    }
                    if (isOpenRouter && m.contains("supported_parameters"))
                    {
                        bool hasTools = false;
                        for (const QJsonValue& sp : m.value("supported_parameters").toArray())
                        {
                            if (sp.toString() == "tools")
                            {
                                hasTools = true;
                                break;
                            }
                        }
                        if (!hasTools)
                        {
                            continue;
                        }
                    }
                    seen.insert(id);

                    const QString lower = id.toLower();
                    ModelDescriptor d;
                    d.id = id;

                    if (isOpenRouter && m.contains("architecture"))
                    {
                        const QJsonObject arch = m.value("architecture").toObject();
                        const QJsonArray inMods = arch.value("input_modalities").toArray();
                        for (const QJsonValue& mv : inMods)
                        {
                            if (mv.toString().compare("image", Qt::CaseInsensitive) == 0)
                            {
                                d.supportsVision = true;
                                break;
                            }
                        }
                        if (!d.supportsVision && arch.value("modality").toString().contains("image", Qt::CaseInsensitive))
                        {
                            d.supportsVision = true;
                        }
                    }
                    else
                    {
                        d.supportsVision = inferVisionByModelName(lower);
                    }

                    if (isOpenRouter && m.contains("pricing"))
                    {
                        const QJsonObject pr = m.value("pricing").toObject();
                        const double pTok = pr.value("prompt").toString().toDouble();
                        const double cTok = pr.value("completion").toString().toDouble();
                        const double pPerM = pTok * 1000000.0;
                        const double cPerM = cTok * 1000000.0;
                        if (pPerM >= 0.0 && cPerM >= 0.0)
                        {
                            d.blendedPerMillionUsd = 0.25 * pPerM + 0.75 * cPerM;
                            d.costTier = costTierFromUsdPerMillion(d.blendedPerMillionUsd);
                        }
                    }
                    if (d.costTier.isEmpty())
                    {
                        d.costTier = inferCostTierByModelName(lower);
                    }
                    d.bestForPose = inferBestForPose(lower, d.supportsVision);
                    list.append(d);
                }
            }

            std::sort(list.begin(), list.end(), [](const ModelDescriptor& a, const ModelDescriptor& b) {
                const int rankA = (a.bestForPose && a.supportsVision) ? 0 : (a.supportsVision ? 1 : 2);
                const int rankB = (b.bestForPose && b.supportsVision) ? 0 : (b.supportsVision ? 1 : 2);
                if (rankA != rankB)
                {
                    return rankA < rankB;
                }
                if (a.costTier.size() != b.costTier.size())
                {
                    return a.costTier.size() < b.costTier.size();
                }
                return a.id.compare(b.id, Qt::CaseInsensitive) < 0;
            });

            callback(list, QString("Ready (%1)").arg(prov.displayName));
        }
    );
}

void LlmClient::fetchOpenRouterCredits(
    const ProviderCredential& cred,
    std::function<void(bool ok, const QString& summaryText)> callback)
{
    const QString token = !cred.apiKey.trimmed().isEmpty() ? cred.apiKey.trimmed() : cred.accessToken.trimmed();
    if (token.isEmpty())
    {
        callback(false, QString());
        return;
    }

    const QMap<QString, QString> headers{{"Authorization", QString("Bearer %1").arg(token)}};
    WinHttpClient::getAsync(
        this,
        "https://openrouter.ai/api/v1/credits",
        headers,
        [callback](const WinHttpResponse& resp) {
            if (!resp.isSuccess())
            {
                callback(false, QString());
                return;
            }
            const QJsonObject root = QJsonDocument::fromJson(resp.body).object();
            const QJsonObject data = root.contains("data") ? root.value("data").toObject() : root;
            const double totalCredits = data.value("total_credits").toDouble(0.0);
            const double totalUsage = data.value("total_usage").toDouble(0.0);
            const double left = std::max(0.0, totalCredits - totalUsage);
            const int usedDecimals = (totalUsage > 0.0 && totalUsage < 0.01) ? 4 : 2;
            const int leftDecimals = (left > 0.0 && left < 0.01) ? 4 : 2;
            const QString msg = QString("Used: $%1 | Left: $%2")
                .arg(QString::number(totalUsage, 'f', usedDecimals))
                .arg(QString::number(left, 'f', leftDecimals));
            callback(true, msg);
        },
        8000
    );
}

void LlmClient::testProviderConnection(
    const ProviderEndpointConfig& prov,
    const ProviderCredential& cred,
    const QString& modelId,
    std::function<void(bool ok, const QString& detail)> callback)
{
    const bool isLocal = prov.baseUrl.contains("localhost") || prov.baseUrl.contains("127.0.0.1");
    if (!cred.hasAnySecret() && !isLocal)
    {
        callback(false, QString("No API key or OAuth sign-in configured for '%1'.").arg(prov.displayName));
        return;
    }

    const QString model = modelId.trimmed().isEmpty() ? prov.defaultModel : modelId.trimmed();
    QString base = prov.baseUrl.trimmed();
    if (base.endsWith('/'))
    {
        base.chop(1);
    }

    if (prov.protocol == "gemini")
    {
        const QString cleanModel = model.startsWith("models/", Qt::CaseInsensitive) ? model.mid(7) : model;
        QMap<QString, QString> headers = buildBaseHeaders(prov);
        if (cred.authType.compare("oauth", Qt::CaseInsensitive) == 0 && !cred.accessToken.isEmpty())
        {
            headers.insert("Authorization", QString("Bearer %1").arg(cred.accessToken));
        }
        else if (!cred.apiKey.isEmpty())
        {
            headers.insert("x-goog-api-key", cred.apiKey.trimmed());
        }
        const QJsonObject body{
            {"contents", QJsonArray{QJsonObject{
                {"role", "user"},
                {"parts", QJsonArray{QJsonObject{{"text", "Reply OK"}}}}
            }}}
        };
        WinHttpClient::postAsync(
            this,
            QString("%1/models/%2:generateContent").arg(base, cleanModel),
            headers,
            QJsonDocument(body).toJson(QJsonDocument::Compact),
            [cleanModel, callback](const WinHttpResponse& resp) {
                if (!resp.isSuccess())
                {
                    callback(false, QString("Gemini (%1) failed: %2").arg(cleanModel, resp.errorText));
                    return;
                }
                callback(true, QString("Connected to Google Gemini (%1).").arg(cleanModel));
            }
        );
        return;
    }

    if (prov.protocol == "anthropic")
    {
        QMap<QString, QString> headers = buildBaseHeaders(prov);
        headers.insert("x-api-key", cred.apiKey.trimmed());
        headers.insert("anthropic-version", "2023-06-01");
        const QJsonObject body{
            {"model", model},
            {"max_tokens", 16},
            {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "Reply OK"}}}}
        };
        WinHttpClient::postAsync(
            this,
            QString("%1/messages").arg(base),
            headers,
            QJsonDocument(body).toJson(QJsonDocument::Compact),
            [model, callback](const WinHttpResponse& resp) {
                callback(resp.isSuccess(),
                         resp.isSuccess() ? QString("Connected to Anthropic (%1).").arg(model) : resp.errorText);
            }
        );
        return;
    }

    QMap<QString, QString> headers = buildBaseHeaders(prov);
    const QString secret = !cred.apiKey.trimmed().isEmpty() ? cred.apiKey.trimmed() : cred.accessToken.trimmed();
    if (!secret.isEmpty())
    {
        headers.insert("Authorization", QString("Bearer %1").arg(secret));
    }
    const QJsonObject body{
        {"model", model},
        {"max_tokens", 16},
        {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "Reply OK"}}}}
    };
    WinHttpClient::postAsync(
        this,
        QString("%1/chat/completions").arg(base),
        headers,
        QJsonDocument(body).toJson(QJsonDocument::Compact),
        [prov, model, callback](const WinHttpResponse& resp) {
            callback(resp.isSuccess(),
                     resp.isSuccess() ? QString("Connected to %1 (%2).").arg(prov.displayName, model) : resp.errorText);
        }
    );
}
