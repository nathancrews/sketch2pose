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
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>

#include "dzaction.h"
#include "dzpane.h"

#include "host/agent_settings.h"
#include "host/credential_vault.h"

class ChatBubbleWidget;
class ChatSessionView;
class LlmClient;
class LoopbackOAuthBroker;
class McpHub;
class McpToolCardWidget;
class PythonEnvManager;
class QComboBox;
class QFrame;
class QHBoxLayout;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTimer;
class StatusDotWidget;
class ThinkingCardWidget;
class VoiceDictationService;

/**
 * Dockable DAZ Studio 6 Open AI Host Pane.
 * Decoupled from Sketch2Pose: manages provider credentials, live SSE thinking/response
 * streaming, multi-chat sessions, Python environment execution, and arbitrary mcp.json servers.
 */
class DzSketch2PosePane : public DzPane
{
    Q_OBJECT
public:
    DzSketch2PosePane();
    ~DzSketch2PosePane() override;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onProviderChanged(int index);
    void onModelChanged(const QString& modelText);
    void onOpenSettings();
    void onReloadMcp();
    void onNewChat();
    void onCopyActiveChat();
    void onToggleUsageRecording();
    void onToggleDiagnosticsDrawer();
    void onOpenConfigFolder();
    void onAttachFiles();
    void onEditLatestKeypointsAndRotations();
    void onCaptureViewportSnapshot();
    void onToggleVoiceMode();
    void onToggleDictate();
    void onSendOrStop();
    void onBusyTick();
    void onPollSceneSelection();

private:
    QFrame* buildHeaderBar();
    QFrame* buildMultiChatBar();
    QFrame* buildDiagnosticsDrawer();
    QFrame* buildComposerBar();

    ChatSessionView* activeSession();
    void switchToChat(int index);
    void closeChatAt(int index);
    void renderChatTabs();

    void refreshProviderCombo();
    void refreshModelCombo();
    void refreshUsageFooterText();
    void pollOpenRouterCredits();
    bool hasAnyConnectedProvider() const;
    void addWelcomeCardIfNeeded(ChatSessionView* session);
    void bootstrapPythonInBackgroundIfNeeded();
    void setBusyState(bool busy, const QString& statusText = QString());
    void updateRecordUsageButtonVisual();
    void rebuildAttachmentChips();
    bool tryHandleClipboardImagePaste();

    struct PoseAnnotationState
    {
        bool valid = false;
        QString sketchPath;
        QJsonObject keypoints;
        QJsonObject visibility;
        QString framing;
        QJsonObject poseIntent;
        QJsonObject depthHints;
        bool hasYaw = false;
        double yawDeg = 0.0;
        bool hasPitch = false;
        double pitchDeg = 0.0;
    };

    void ensureThinkingCard(const QString& stepHint);
    void finalizeThinkingCard(bool cancelled);
    void finalizeStreamingBubble();
    void appendDiagLine(const QString& line);
    PoseAnnotationState parseAnnotationArgs(const QJsonObject& args) const;
    void solveAnnotationAndOpenEditor(const PoseAnnotationState& ann);
    void reviewPoseDocument(const QString& docPath);
    QString resolveLatestPoseDocumentPath() const;
    void recordAcceptedPoseSummary(const QString& docPath, const QJsonObject& doc);

    AgentSettings m_settings;
    CredentialVault m_vault;
    PythonEnvManager* m_pythonEnv = nullptr;
    McpHub* m_mcpHub = nullptr;
    LlmClient* m_llmClient = nullptr;
    LoopbackOAuthBroker* m_oauthBroker = nullptr;
    VoiceDictationService* m_voice = nullptr;
    QPointer<QFrame> m_welcomeCard;
    bool m_pythonBootstrapping = false;

    // Header bar
    StatusDotWidget* m_statusDot = nullptr;
    QLabel* m_headerStatusText = nullptr;
    QPushButton* m_voiceBadgeBtn = nullptr;
    QComboBox* m_providerCombo = nullptr;
    QComboBox* m_modelCombo = nullptr;

    // Multi-chat bar & stacked sessions
    QWidget* m_chatTabsRowWidget = nullptr;
    QHBoxLayout* m_chatTabsRowLayout = nullptr;
    QPushButton* m_recUsageBtn = nullptr;
    QStackedWidget* m_chatPagesStack = nullptr;
    QVector<ChatSessionView*> m_sessions;
    int m_activeChatIndex = -1;
    int m_nextChatNumber = 1;
    int m_overallTotalTokens = 0;
    QString m_liveCreditsSuffix;

    // Active turn widgets
    QPointer<ThinkingCardWidget> m_activeThinking;
    QPointer<McpToolCardWidget> m_activeTool;
    QPointer<ChatBubbleWidget> m_activeStream;

    // Diagnostics drawer
    QFrame* m_diagDrawer = nullptr;
    QPlainTextEdit* m_diagLogBox = nullptr;

    // Composer & live progress banner
    QLabel* m_activityStatusLabel = nullptr;
    QLabel* m_selectionBadge = nullptr;
    QLabel* m_usageStatusLabel = nullptr;
    QProgressBar* m_activityProgressBar = nullptr;
    QWidget* m_attachmentChipsWidget = nullptr;
    QHBoxLayout* m_attachmentChipsLayout = nullptr;
    QStringList m_attachmentPaths;
    QPlainTextEdit* m_promptEdit = nullptr;
    QPushButton* m_dictateBtn = nullptr;
    QPushButton* m_sendOrStopBtn = nullptr;

    PoseAnnotationState m_stagingAnnotation;
    PoseAnnotationState m_pendingAutoOpen;
    PoseAnnotationState m_lastAnnotation;
    QString m_lastPoseDocPath;

    bool m_isBusy = false;
    bool m_autoSendAfterDictation = false;
    QString m_currentBusyStepText;
    QElapsedTimer m_turnElapsed;
    QTimer* m_busyTimer = nullptr;
    QTimer* m_selectionPollTimer = nullptr;
};

class DzSketch2PosePaneAction : public DzPaneAction
{
    Q_OBJECT
public:
    DzSketch2PosePaneAction()
        : DzPaneAction(DzSketch2PosePane::staticMetaObject.className())
    {
        setObjectName(DzSketch2PosePaneAction::staticMetaObject.className());
    }
};
