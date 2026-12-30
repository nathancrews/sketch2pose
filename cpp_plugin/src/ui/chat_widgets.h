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

#include <QElapsedTimer>
#include <QFrame>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QScrollArea>
#include <QString>
#include <QStringList>

#include "host/llm_client.h"

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;
class QWidget;

/**
 * Geometric 9x9 circular health indicator widget (Ready / Warning / Error).
 */
class StatusDotWidget : public QFrame
{
    Q_OBJECT
public:
    enum class State
    {
        Ready,
        Warning,
        Error
    };

    explicit StatusDotWidget(QWidget* parent = nullptr);
    void setState(State state);
};

/**
 * Selectable chat message card for User or AI Agent turns, supporting live SSE token streaming.
 */
class ChatBubbleWidget : public QFrame
{
    Q_OBJECT
public:
    enum class Role
    {
        User,
        Assistant
    };

    explicit ChatBubbleWidget(
        Role role,
        const QString& initialMarkdown = QString(),
        const QStringList& attachments = QStringList(),
        QWidget* parent = nullptr
    );

    void appendDelta(const QString& delta);
    const QString& rawMarkdown() const { return m_rawMarkdown; }
    bool isUserRole() const { return m_isUser; }

private:
    bool m_isUser = false;
    QString m_rawMarkdown;
    QLabel* m_bodyLabel = nullptr;
    QPushButton* m_copyBtn = nullptr;
};

/**
 * Collapsible live reasoning / thinking stream card with elapsed duration tracking.
 */
class ThinkingCardWidget : public QFrame
{
    Q_OBJECT
public:
    explicit ThinkingCardWidget(const QString& initialStepHint, QWidget* parent = nullptr);

    void appendDelta(const QString& delta);
    void tickElapsed(const QString& fallbackStepText);
    bool finalize(bool cancelled);
    bool hasThoughtContent() const;
    QString thoughtText() const;

private:
    void updateHeaderLabel(const QString& statusSuffix);

    QPushButton* m_headerBtn = nullptr;
    QPushButton* m_copyBtn = nullptr;
    QPlainTextEdit* m_textBox = nullptr;
    QElapsedTimer m_timer;
    bool m_active = true;
};

/**
 * Collapsible MCP tool execution step card with JSON Args/Output viewer and inline image previews.
 */
class McpToolCardWidget : public QFrame
{
    Q_OBJECT
public:
    explicit McpToolCardWidget(
        const QString& toolName,
        const QString& argsJson,
        QWidget* parent = nullptr
    );

    void tickElapsed();
    void markCompleted(
        const QString& resultText,
        const QList<QPair<QString, QString>>& images
    );
    void markStopped();
    bool isCompleted() const { return m_completed; }
    QString detailText() const;

private:
    QString m_toolName;
    QString m_argsJson;
    QPushButton* m_headerBtn = nullptr;
    QPushButton* m_copyBtn = nullptr;
    QWidget* m_bodyWrap = nullptr;
    QPlainTextEdit* m_detailBox = nullptr;
    QVBoxLayout* m_imageLayout = nullptr;
    QElapsedTimer m_timer;
    bool m_completed = false;
};

/**
 * Encapsulates a single multi-chat tab's scrollable message list, token counters, and LLM history.
 */
class ChatSessionView : public QScrollArea
{
    Q_OBJECT
public:
    explicit ChatSessionView(const QString& chatId, const QString& title, QWidget* parent = nullptr);

    const QString& chatId() const { return m_chatId; }
    const QString& title() const { return m_title; }
    void setTitle(const QString& title) { m_title = title; }

    LlmConversationSnapshot& history() { return m_history; }
    const LlmConversationSnapshot& history() const { return m_history; }

    int sessionTokens() const { return m_sessionTokens; }
    bool isRecordingUsage() const { return m_isRecordingUsage; }
    int recordedPromptTokens() const { return m_recordedPromptTokens; }
    int recordedCompletionTokens() const { return m_recordedCompletionTokens; }
    int recordedTotalTokens() const { return m_recordedTotalTokens; }

    void recordTokenUsage(int promptTok, int completionTok, int totalTok);
    void startUsageRecording();
    double stopUsageRecording();
    void resetSession();

    void addCardWidget(QWidget* widget, int leftIndentPx = 0);
    void scrollToBottom();
    QString exportTranscriptText() const;

private:
    QString m_chatId;
    QString m_title;
    QWidget* m_container = nullptr;
    QVBoxLayout* m_layout = nullptr;
    LlmConversationSnapshot m_history;

    int m_sessionTokens = 0;
    bool m_isRecordingUsage = false;
    int m_recordedPromptTokens = 0;
    int m_recordedCompletionTokens = 0;
    int m_recordedTotalTokens = 0;
    QElapsedTimer m_recordTimer;
};
