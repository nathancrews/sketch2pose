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

#include "ui/ai_host_pane.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLabel>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QTextCursor>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include "dz3dviewport.h"
#include "dzapp.h"
#include "dzmainwindow.h"
#include "dzplugin.h"
#include "dzviewport.h"
#include "dzviewportmgr.h"

#include "daz/daz_bridge_service.h"
#include "host/llm_client.h"
#include "host/mcp_hub.h"
#include "host/oauth_broker.h"
#include "host/python_env_manager.h"
#include "host/voice_dictation.h"
#include "version.h"
#include "ui/chat_widgets.h"
#include "ui/host_theme.h"
#include "ui/keypoint_editor_dialog.h"
#include "ui/settings_dialog.h"

DZ_PLUGIN_CLASS_GUID(DzSketch2PosePane,       7F2E9B14-6D31-4C8A-9E20-1B4A8C7D5E01);
DZ_PLUGIN_CLASS_GUID(DzSketch2PosePaneAction, 7F2E9B14-6D31-4C8A-9E20-1B4A8C7D5E02);

namespace {

QString formatTokenShort(int tokens)
{
    if (tokens >= 1000)
    {
        return QString("%1k").arg(QString::number(tokens / 1000.0, 'f', 1));
    }
    return QString::number(tokens);
}

QPushButton* makeHeaderButton(const QString& text, const QString& tooltip, QWidget* parent)
{
    auto* btn = new QPushButton(text, parent);
    btn->setObjectName("SmallHeaderBtn");
    btn->setToolTip(tooltip);
    btn->setCursor(Qt::PointingHandCursor);
    return btn;
}

} // namespace

DzSketch2PosePane::DzSketch2PosePane()
    : DzPane("Sketch2PoseAIHost")
{
    setLabel(tr("Sketch2Pose AI Host"));
    setStyleSheet(HostTheme::paneStyleSheet());
    installEventFilter(this);

    m_settings = AgentSettingsStore::load();
    m_vault.reload();

    const bool httpOk = DazBridgeService::instance().ensureStarted(18490);

    m_pythonEnv = new PythonEnvManager(this);
    m_mcpHub = new McpHub(m_pythonEnv, this);
    m_llmClient = new LlmClient(m_mcpHub, &m_vault, this);
    m_oauthBroker = new LoopbackOAuthBroker(&m_vault, this);
    m_voice = new VoiceDictationService(&m_vault, this);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    root->addWidget(buildHeaderBar());
    root->addWidget(buildMultiChatBar());

    m_chatPagesStack = new QStackedWidget(this);
    root->addWidget(m_chatPagesStack, 1);

    root->addWidget(buildDiagnosticsDrawer());
    root->addWidget(buildComposerBar());

    m_busyTimer = new QTimer(this);
    m_busyTimer->setInterval(200);
    connect(m_busyTimer, &QTimer::timeout, this, &DzSketch2PosePane::onBusyTick);

    m_selectionPollTimer = new QTimer(this);
    m_selectionPollTimer->setInterval(2500);
    connect(m_selectionPollTimer, &QTimer::timeout, this, &DzSketch2PosePane::onPollSceneSelection);
    m_selectionPollTimer->start();

    connect(&DazBridgeService::instance(), &DazBridgeService::poseWorkflowAccepted, this,
        [this](const QString& docPath, const QJsonObject& doc) {
            if (!docPath.isEmpty())
            {
                m_lastPoseDocPath = docPath;
            }
            recordAcceptedPoseSummary(docPath, doc);
        }
    );

    // Wire LLM streaming & tool execution signals
    connect(m_llmClient, &LlmClient::statusMessage, this, [this](const QString& msg) {
        m_currentBusyStepText = msg;
        if (m_isBusy)
        {
            onBusyTick();
        }
    });
    connect(m_llmClient, &LlmClient::diagnosticTrace, this, [this](const QString& line) {
        appendDiagLine(line);
    });
    connect(m_llmClient, &LlmClient::thoughtDelta, this, [this](const QString& delta) {
        if (delta.isEmpty())
        {
            return;
        }
        ensureThinkingCard(QStringLiteral("Model Thinking"));
        if (m_activeThinking)
        {
            m_activeThinking->appendDelta(delta);
        }
        if (ChatSessionView* s = activeSession())
        {
            s->scrollToBottom();
        }
    });
    connect(m_llmClient, &LlmClient::textDelta, this, [this](const QString& delta) {
        if (delta.isEmpty())
        {
            return;
        }
        finalizeThinkingCard(false);
        ChatSessionView* s = activeSession();
        if (!s)
        {
            return;
        }
        if (!m_activeStream)
        {
            m_activeStream = new ChatBubbleWidget(ChatBubbleWidget::Role::Assistant, delta, QStringList(), s);
            s->addCardWidget(m_activeStream);
        }
        else
        {
            m_activeStream->appendDelta(delta);
            s->scrollToBottom();
        }
    });
    connect(m_llmClient, &LlmClient::toolCallStarted, this, [this](const QString& name, const QString& argsJson) {
        finalizeThinkingCard(false);
        finalizeStreamingBubble();
        m_currentBusyStepText = QString("Running MCP tool: %1").arg(name);
        onBusyTick();
        if (ChatSessionView* s = activeSession())
        {
            m_activeTool = new McpToolCardWidget(name, argsJson, s);
            if (name.endsWith("annotate_sketch_keypoints", Qt::CaseInsensitive))
            {
                const QJsonObject argsObj = QJsonDocument::fromJson(argsJson.toUtf8()).object();
                m_stagingAnnotation = parseAnnotationArgs(argsObj);
            }
            s->addCardWidget(m_activeTool);
        }
    });
    connect(
        m_llmClient,
        &LlmClient::toolCallFinished,
        this,
        [this](const QString& name, const QString& resultText, const QList<QPair<QString, QString>>& images) {
            if (m_activeTool)
            {
                m_activeTool->markCompleted(resultText, images);
                m_activeTool = nullptr;
            }
            if (name.endsWith("annotate_sketch_keypoints", Qt::CaseInsensitive) && m_stagingAnnotation.valid)
            {
                m_pendingAutoOpen = m_stagingAnnotation;
                m_lastAnnotation = m_stagingAnnotation;
                m_stagingAnnotation = PoseAnnotationState();
            }
            else if (name.endsWith("solve_pose", Qt::CaseInsensitive))
            {
                const QString docPath = QJsonDocument::fromJson(resultText.toUtf8())
                    .object().value("document_saved_to").toString();
                if (!docPath.isEmpty())
                {
                    m_lastPoseDocPath = docPath;
                }
            }
            if (ChatSessionView* s = activeSession())
            {
                s->scrollToBottom();
            }
        }
    );
    connect(
        m_llmClient,
        &LlmClient::usageUpdated,
        this,
        [this](const QString&, const QString&, int promptTok, int compTok, int totalTok) {
            m_overallTotalTokens += totalTok;
            if (ChatSessionView* s = activeSession())
            {
                s->recordTokenUsage(promptTok, compTok, totalTok);
            }
            updateRecordUsageButtonVisual();
            renderChatTabs();
            refreshUsageFooterText();
        }
    );
    connect(m_llmClient, &LlmClient::assistantReply, this, [this](const QString& finalText) {
        finalizeThinkingCard(false);
        if (m_activeStream)
        {
            finalizeStreamingBubble();
        }
        else if (!finalText.trimmed().isEmpty())
        {
            if (ChatSessionView* s = activeSession())
            {
                s->addCardWidget(new ChatBubbleWidget(ChatBubbleWidget::Role::Assistant, finalText, QStringList(), s));
            }
        }
        if (ChatSessionView* s = activeSession())
        {
            s->history() = m_llmClient->snapshotConversation();
        }
        setBusyState(false);
        pollOpenRouterCredits();
        onPollSceneSelection();

        if (m_pendingAutoOpen.valid)
        {
            const PoseAnnotationState ann = m_pendingAutoOpen;
            m_pendingAutoOpen = PoseAnnotationState();
            QTimer::singleShot(40, this, [this, ann]() {
                solveAnnotationAndOpenEditor(ann);
            });
        }
    });
    connect(m_llmClient, &LlmClient::turnCancelled, this, [this]() {
        finalizeThinkingCard(true);
        finalizeStreamingBubble();
        m_stagingAnnotation = PoseAnnotationState();
        m_pendingAutoOpen = PoseAnnotationState();
        if (m_activeTool && !m_activeTool->isCompleted())
        {
            m_activeTool->markStopped();
            m_activeTool = nullptr;
        }
        setBusyState(false, QStringLiteral("Stopped - ready for next prompt"));
    });
    connect(m_llmClient, &LlmClient::errorOccurred, this, [this](const QString& err) {
        finalizeThinkingCard(false);
        finalizeStreamingBubble();
        m_stagingAnnotation = PoseAnnotationState();
        m_pendingAutoOpen = PoseAnnotationState();
        appendDiagLine("Error: " + err);
        if (ChatSessionView* s = activeSession())
        {
            s->addCardWidget(new ChatBubbleWidget(ChatBubbleWidget::Role::Assistant, QString("**Error:** %1").arg(err), QStringList(), s));
        }
        setBusyState(false);
        m_activityStatusLabel->setText("Error - ready to retry");
        m_activityStatusLabel->setStyleSheet("color: #f87171; font-size: 11.5px; font-weight: 600;");
    });

    // Wire Voice Dictation
    connect(m_voice, &VoiceDictationService::recordingStarted, this, [this]() {
        m_dictateBtn->setText("Stop Mic");
        m_dictateBtn->setStyleSheet(
            "background-color: #451a1f; color: #fca5a5; border: 1px solid #991b1b; "
            "border-radius: 4px; padding: 5px 12px; font-size: 11.5px; font-weight: 700;"
        );
        m_activityStatusLabel->setText("Listening... (click Send to transcribe & send)");
        m_activityStatusLabel->setStyleSheet("color: #fca5a5; font-size: 11.5px; font-weight: 600;");
        appendDiagLine("Microphone dictation started...");
    });
    connect(m_voice, &VoiceDictationService::transcribing, this, [this]() {
        m_dictateBtn->setText("Transcribing...");
        m_dictateBtn->setEnabled(false);
        m_dictateBtn->setStyleSheet("");
        m_activityStatusLabel->setText("Working: Transcribing voice...");
        m_activityStatusLabel->setStyleSheet("color: #60a5fa; font-size: 11.5px; font-weight: 600;");
    });
    connect(m_voice, &VoiceDictationService::transcriptionReady, this, [this](const QString& text) {
        m_dictateBtn->setText("Dictate");
        m_dictateBtn->setEnabled(true);
        m_dictateBtn->setStyleSheet("");
        appendDiagLine(QString("Dictation transcribed (%1 chars).").arg(text.size()));

        if (!text.isEmpty())
        {
            const QString existing = m_promptEdit->toPlainText().trimmed();
            m_promptEdit->setPlainText(existing.isEmpty() ? text : (existing + " " + text));
            m_promptEdit->setFocus();
            QTextCursor cur = m_promptEdit->textCursor();
            cur.movePosition(QTextCursor::End);
            m_promptEdit->setTextCursor(cur);
        }

        const bool shouldAutoSend = m_autoSendAfterDictation;
        m_autoSendAfterDictation = false;
        if (shouldAutoSend)
        {
            onSendOrStop();
            return;
        }
        setBusyState(false);
    });
    connect(m_voice, &VoiceDictationService::transcriptionFailed, this, [this](const QString& err) {
        m_autoSendAfterDictation = false;
        m_dictateBtn->setText("Dictate");
        m_dictateBtn->setEnabled(true);
        m_dictateBtn->setStyleSheet("");
        appendDiagLine("Dictation error: " + err);
        if (ChatSessionView* s = activeSession())
        {
            s->addCardWidget(new ChatBubbleWidget(ChatBubbleWidget::Role::Assistant, QString("**Voice Dictation Error:** %1").arg(err), QStringList(), s));
        }
        setBusyState(false);
    });

    onNewChat();
    refreshProviderCombo();
    refreshModelCombo();
    refreshUsageFooterText();
    pollOpenRouterCredits();
    onPollSceneSelection();

    appendDiagLine(
        httpOk
            ? QString("S2P Bridge RPC listening on http://127.0.0.1:%1").arg(DazBridgeService::instance().port())
            : QStringLiteral("Warning: S2P Bridge port 18490 already bound.")
    );
    appendDiagLine(PythonEnvManager::statusSummary());

    connect(m_oauthBroker, &LoopbackOAuthBroker::signInProgress, this, [this](const QString& msg) {
        if (m_activityStatusLabel)
        {
            m_activityStatusLabel->setText(msg);
            m_activityStatusLabel->setStyleSheet("color: #60a5fa; font-size: 11.5px; font-weight: 600;");
        }
        appendDiagLine(msg);
    });
    connect(m_oauthBroker, &LoopbackOAuthBroker::signInSucceeded, this, [this](const QString& providerId, const QString& label) {
        m_settings.activeProvider = providerId;
        if (const ProviderEndpointConfig* p = m_settings.findProvider(providerId))
        {
            if (!p->defaultModel.isEmpty())
            {
                m_settings.activeModel = p->defaultModel;
            }
        }
        AgentSettingsStore::save(m_settings);
        m_vault.reload();
        refreshProviderCombo();
        refreshModelCombo();
        refreshUsageFooterText();
        pollOpenRouterCredits();
        if (m_welcomeCard)
        {
            m_welcomeCard->setVisible(false);
        }
        if (ChatSessionView* s = activeSession())
        {
            s->addCardWidget(new ChatBubbleWidget(
                ChatBubbleWidget::Role::Assistant,
                QString("**Connected (%1):** %2\n\nYou are ready to go! Click **+ File** (or press `Ctrl+V`) to attach a character sketch or photo, then press **Enter**.")
                    .arg(providerId, label),
                QStringList(),
                s
            ));
        }
        setBusyState(false, QStringLiteral("Ready - paste a sketch or type a prompt"));
        if (m_promptEdit)
        {
            m_promptEdit->setFocus();
        }
    });
    connect(m_oauthBroker, &LoopbackOAuthBroker::signInFailed, this, [this](const QString& providerId, const QString& err) {
        appendDiagLine(QString("Sign-in failed (%1): %2").arg(providerId, err));
        if (ChatSessionView* s = activeSession())
        {
            s->addCardWidget(new ChatBubbleWidget(
                ChatBubbleWidget::Role::Assistant,
                QString("**Sign-In Failed (%1):** %2").arg(providerId, err),
                QStringList(),
                s
            ));
        }
        setBusyState(false, QStringLiteral("Sign-in canceled or failed"));
    });

    QTimer::singleShot(450, this, &DzSketch2PosePane::onReloadMcp);
    QTimer::singleShot(1400, this, &DzSketch2PosePane::bootstrapPythonInBackgroundIfNeeded);
}

DzSketch2PosePane::~DzSketch2PosePane()
{
    if (m_busyTimer)
    {
        m_busyTimer->stop();
    }
    if (m_selectionPollTimer)
    {
        m_selectionPollTimer->stop();
    }
    if (m_llmClient)
    {
        m_llmClient->cancelActiveRequest();
    }
    if (m_mcpHub)
    {
        m_mcpHub->stopAll();
    }
}

QFrame* DzSketch2PosePane::buildHeaderBar()
{
    auto* bar = new QFrame(this);
    bar->setObjectName("HeaderBar");
    auto* stack = new QVBoxLayout(bar);
    stack->setContentsMargins(8, 6, 8, 6);
    stack->setSpacing(6);

    auto* row1 = new QHBoxLayout();
    row1->setSpacing(6);

    m_statusDot = new StatusDotWidget(bar);
    row1->addWidget(m_statusDot);

    auto* titleLbl = new QLabel(QString("Sketch2Pose %1").arg(QStringLiteral(PLUGIN_VERSION_STRING)), bar);
    titleLbl->setStyleSheet("color: #e6edf3; font-size: 13px; font-weight: 700;");
    row1->addWidget(titleLbl);

    m_headerStatusText = new QLabel("Starting MCP...", bar);
    m_headerStatusText->setStyleSheet("color: #6e7f94; font-size: 10.5px;");
    m_headerStatusText->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_headerStatusText->setMinimumWidth(0);
    row1->addWidget(m_headerStatusText, 1);

    m_voiceBadgeBtn = makeHeaderButton(
        m_settings.sttMode.compare("cloud", Qt::CaseInsensitive) == 0 ? "Voice: Cloud" : "Voice: Local",
        "Switch voice dictation between Local Offline Whisper and Cloud AI (Shortcut: F9)",
        bar
    );
    connect(m_voiceBadgeBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onToggleVoiceMode);
    row1->addWidget(m_voiceBadgeBtn);

    auto* logsBtn = makeHeaderButton("Logs", "Show/Hide live host & MCP diagnostic trace", bar);
    connect(logsBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onToggleDiagnosticsDrawer);
    row1->addWidget(logsBtn);

    auto* settingsBtn = makeHeaderButton("Settings", "Configure AI accounts, models, Python environment, and mcp.json", bar);
    connect(settingsBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onOpenSettings);
    row1->addWidget(settingsBtn);
    stack->addLayout(row1);

    auto* row2 = new QHBoxLayout();
    row2->setSpacing(6);

    auto* modelLbl = new QLabel("Model:", bar);
    modelLbl->setStyleSheet("color: #9fb0c3; font-size: 11px;");
    row2->addWidget(modelLbl);

    m_providerCombo = new QComboBox(bar);
    m_providerCombo->setMinimumWidth(0);
    m_providerCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_providerCombo->setMinimumContentsLength(6);
    m_providerCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_providerCombo->setToolTip("Select connected AI service");
    connect(m_providerCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DzSketch2PosePane::onProviderChanged);
    row2->addWidget(m_providerCombo, 1);

    m_modelCombo = new QComboBox(bar);
    m_modelCombo->setEditable(true);
    m_modelCombo->setMinimumWidth(0);
    m_modelCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_modelCombo->setMinimumContentsLength(8);
    m_modelCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_modelCombo->setToolTip("Select or enter model ID");
    connect(m_modelCombo, &QComboBox::currentTextChanged, this, &DzSketch2PosePane::onModelChanged);
    row2->addWidget(m_modelCombo, 2);

    stack->addLayout(row2);
    return bar;
}

QFrame* DzSketch2PosePane::buildMultiChatBar()
{
    auto* bar = new QFrame(this);
    bar->setObjectName("MultiChatBar");
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(6, 4, 6, 4);
    row->setSpacing(4);

    auto* tabsScroll = new QScrollArea(bar);
    tabsScroll->setWidgetResizable(true);
    tabsScroll->setFixedHeight(26);
    tabsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tabsScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tabsScroll->setStyleSheet("background: transparent; border: none;");

    m_chatTabsRowWidget = new QWidget(tabsScroll);
    m_chatTabsRowWidget->setStyleSheet("background: transparent;");
    m_chatTabsRowLayout = new QHBoxLayout(m_chatTabsRowWidget);
    m_chatTabsRowLayout->setContentsMargins(0, 0, 0, 0);
    m_chatTabsRowLayout->setSpacing(4);
    m_chatTabsRowLayout->addStretch(1);
    tabsScroll->setWidget(m_chatTabsRowWidget);
    row->addWidget(tabsScroll, 1);

    m_recUsageBtn = makeHeaderButton("Rec Usage", "Record token usage metrics for this chat", bar);
    connect(m_recUsageBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onToggleUsageRecording);
    row->addWidget(m_recUsageBtn);

    auto* copyChatBtn = makeHeaderButton("Copy Chat", "Copy entire active chat transcript to clipboard", bar);
    connect(copyChatBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onCopyActiveChat);
    row->addWidget(copyChatBtn);

    auto* newChatBtn = makeHeaderButton("+ New Chat", "Start a parallel chat thread", bar);
    connect(newChatBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onNewChat);
    row->addWidget(newChatBtn);

    return bar;
}

QFrame* DzSketch2PosePane::buildDiagnosticsDrawer()
{
    m_diagDrawer = new QFrame(this);
    m_diagDrawer->setObjectName("DiagDrawer");
    m_diagDrawer->setVisible(false);

    auto* layout = new QVBoxLayout(m_diagDrawer);
    layout->setContentsMargins(8, 6, 8, 6);
    layout->setSpacing(4);

    auto* topRow = new QHBoxLayout();
    auto* title = new QLabel("Live Host & MCP Diagnostics", m_diagDrawer);
    title->setStyleSheet("color: #9fb0c3; font-size: 10.5px; font-weight: 600;");
    topRow->addWidget(title, 1);

    auto* reloadBtn = makeHeaderButton("Reload MCP", "Restart configured mcp.json servers", m_diagDrawer);
    connect(reloadBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onReloadMcp);
    topRow->addWidget(reloadBtn);

    auto* openFolderBtn = makeHeaderButton("Open Config", "Open host configuration directory", m_diagDrawer);
    connect(openFolderBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onOpenConfigFolder);
    topRow->addWidget(openFolderBtn);
    layout->addLayout(topRow);

    m_diagLogBox = new QPlainTextEdit(m_diagDrawer);
    m_diagLogBox->setObjectName("MonospaceDetail");
    m_diagLogBox->setReadOnly(true);
    m_diagLogBox->setFixedHeight(120);
    layout->addWidget(m_diagLogBox);

    return m_diagDrawer;
}

QFrame* DzSketch2PosePane::buildComposerBar()
{
    auto* bar = new QFrame(this);
    bar->setObjectName("ComposerBar");
    auto* stack = new QVBoxLayout(bar);
    stack->setContentsMargins(8, 7, 8, 8);
    stack->setSpacing(5);

    // Row 1: Activity Status + Active DAZ Figure Badge + "+ File"
    auto* ctxRow = new QHBoxLayout();
    ctxRow->setSpacing(6);

    m_activityStatusLabel = new QLabel("Ready", bar);
    m_activityStatusLabel->setStyleSheet("color: #34d399; font-size: 11.5px; font-weight: 600;");
    m_activityStatusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_activityStatusLabel->setMinimumWidth(0);
    ctxRow->addWidget(m_activityStatusLabel, 1);

    m_selectionBadge = new QLabel(bar);
    m_selectionBadge->setStyleSheet(
        "background-color: #131922; color: #60a5fa; border: 1px solid #1f2836; "
        "border-radius: 4px; padding: 2px 6px; font-size: 10px;"
    );
    m_selectionBadge->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    m_selectionBadge->setMinimumWidth(0);
    m_selectionBadge->setVisible(false);
    ctxRow->addWidget(m_selectionBadge);

    auto* editPoseBtn = makeHeaderButton("Keypoints / Rot", "Open the Unified 2D/3D Pose Editor (remembers last model, pose, image, and keypoints)", bar);
    connect(editPoseBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onEditLatestKeypointsAndRotations);
    ctxRow->addWidget(editPoseBtn);

    auto* snapBtn = makeHeaderButton("+ View", "Capture a snapshot of the current 3D model view", bar);
    connect(snapBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onCaptureViewportSnapshot);
    ctxRow->addWidget(snapBtn);

    auto* attachBtn = makeHeaderButton("+ File", "Attach image, script, or document", bar);
    connect(attachBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onAttachFiles);
    ctxRow->addWidget(attachBtn);
    stack->addLayout(ctxRow);

    // Row 2: Model & Token Usage Banner + Animated Indeterminate Progress Bar
    auto* banner = new QFrame(bar);
    banner->setObjectName("ActivityBanner");
    auto* bannerLayout = new QVBoxLayout(banner);
    bannerLayout->setContentsMargins(7, 4, 7, 4);
    bannerLayout->setSpacing(3);

    m_usageStatusLabel = new QLabel("openrouter | Chat: 0 tok", banner);
    m_usageStatusLabel->setStyleSheet("color: #9fb0c3; font-size: 10.5px;");
    m_usageStatusLabel->setWordWrap(true);
    m_usageStatusLabel->setMinimumWidth(0);
    bannerLayout->addWidget(m_usageStatusLabel);

    m_activityProgressBar = new QProgressBar(banner);
    m_activityProgressBar->setObjectName("ActivityProgress");
    m_activityProgressBar->setRange(0, 0);
    m_activityProgressBar->setFixedHeight(4);
    m_activityProgressBar->setTextVisible(false);
    m_activityProgressBar->setVisible(false);
    bannerLayout->addWidget(m_activityProgressBar);
    stack->addWidget(banner);

    // Row 3: Pending Attachment Chips
    m_attachmentChipsWidget = new QWidget(bar);
    m_attachmentChipsWidget->setVisible(false);
    m_attachmentChipsLayout = new QHBoxLayout(m_attachmentChipsWidget);
    m_attachmentChipsLayout->setContentsMargins(0, 0, 0, 0);
    m_attachmentChipsLayout->setSpacing(5);
    m_attachmentChipsLayout->addStretch(1);
    stack->addWidget(m_attachmentChipsWidget);

    // Row 4: Multi-line Input Box
    m_promptEdit = new QPlainTextEdit(bar);
    m_promptEdit->setObjectName("ComposerInput");
    m_promptEdit->setPlaceholderText(
        "Type a prompt, attach a file, or press Ctrl+V to paste an image...\n"
        "Enter sends | Shift+Enter inserts newline | F9 toggles voice dictation"
    );
    m_promptEdit->setMinimumHeight(76);
    m_promptEdit->setMaximumHeight(140);
    m_promptEdit->installEventFilter(this);
    stack->addWidget(m_promptEdit);

    // Row 5: Dictate + Send / Stop
    auto* actionRow = new QHBoxLayout();
    actionRow->setSpacing(8);

    m_dictateBtn = new QPushButton("Dictate", bar);
    m_dictateBtn->setObjectName("DictateBtn");
    m_dictateBtn->setCursor(Qt::PointingHandCursor);
    m_dictateBtn->setToolTip("Toggle voice dictation (Shortcut: F9). Click Send while listening to transcribe & send.");
    connect(m_dictateBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onToggleDictate);
    actionRow->addWidget(m_dictateBtn);

    actionRow->addStretch(1);

    m_sendOrStopBtn = new QPushButton("Send", bar);
    m_sendOrStopBtn->setObjectName("SendBtn");
    m_sendOrStopBtn->setCursor(Qt::PointingHandCursor);
    m_sendOrStopBtn->setToolTip("Send prompt (Enter) or Stop active AI turn");
    connect(m_sendOrStopBtn, &QPushButton::clicked, this, &DzSketch2PosePane::onSendOrStop);
    actionRow->addWidget(m_sendOrStopBtn);

    stack->addLayout(actionRow);
    return bar;
}

bool DzSketch2PosePane::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::ShortcutOverride)
    {
        QWidget* focusW = QApplication::focusWidget();
        if (focusW && (focusW == this || this->isAncestorOf(focusW)))
        {
            auto* ke = static_cast<QKeyEvent*>(event);
            const bool ctrl = (ke->modifiers() & Qt::ControlModifier);
            if (ctrl && (ke->key() == Qt::Key_C || ke->key() == Qt::Key_A
                         || ke->key() == Qt::Key_V || ke->key() == Qt::Key_X))
            {
                event->accept();
                return true;
            }
        }
    }

    if (event->type() == QEvent::KeyPress)
    {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_F9 && ke->modifiers() == Qt::NoModifier)
        {
            onToggleDictate();
            return true;
        }

        if (watched == m_promptEdit)
        {
            const bool isEnter = (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter);
            if (isEnter && !(ke->modifiers() & Qt::ShiftModifier))
            {
                if (!m_isBusy)
                {
                    onSendOrStop();
                }
                return true;
            }
            if (ke->key() == Qt::Key_V && (ke->modifiers() & Qt::ControlModifier))
            {
                if (tryHandleClipboardImagePaste())
                {
                    return true;
                }
            }
        }
    }
    return DzPane::eventFilter(watched, event);
}

ChatSessionView* DzSketch2PosePane::activeSession()
{
    if (m_activeChatIndex >= 0 && m_activeChatIndex < m_sessions.size())
    {
        return m_sessions[m_activeChatIndex];
    }
    return nullptr;
}

void DzSketch2PosePane::onNewChat()
{
    if (m_isBusy)
    {
        m_llmClient->cancelActiveRequest();
    }
    if (ChatSessionView* prev = activeSession())
    {
        prev->history() = m_llmClient->snapshotConversation();
    }

    const QString id = QUuid::createUuid().toString(QUuid::Id128).left(8);
    const QString title = QString("Chat %1").arg(m_nextChatNumber++);
    auto* view = new ChatSessionView(id, title, m_chatPagesStack);
    m_chatPagesStack->addWidget(view);
    m_sessions.append(view);
    switchToChat(m_sessions.size() - 1);
    addWelcomeCardIfNeeded(view);
}

void DzSketch2PosePane::switchToChat(int index)
{
    if (index < 0 || index >= m_sessions.size())
    {
        return;
    }
    if (m_isBusy && index != m_activeChatIndex)
    {
        m_llmClient->cancelActiveRequest();
    }
    if (ChatSessionView* prev = activeSession())
    {
        prev->history() = m_llmClient->snapshotConversation();
    }

    m_activeChatIndex = index;
    ChatSessionView* curr = m_sessions[m_activeChatIndex];
    m_chatPagesStack->setCurrentWidget(curr);
    m_llmClient->restoreConversation(curr->history());

    m_activeThinking = nullptr;
    m_activeTool = nullptr;
    m_activeStream = nullptr;

    updateRecordUsageButtonVisual();
    renderChatTabs();
    refreshUsageFooterText();
}

void DzSketch2PosePane::closeChatAt(int index)
{
    if (index < 0 || index >= m_sessions.size())
    {
        return;
    }
    if (m_sessions.size() == 1)
    {
        m_llmClient->clearConversation();
        m_sessions[0]->resetSession();
        m_activeThinking = nullptr;
        m_activeTool = nullptr;
        m_activeStream = nullptr;
        addWelcomeCardIfNeeded(m_sessions[0]);
        updateRecordUsageButtonVisual();
        renderChatTabs();
        refreshUsageFooterText();
        return;
    }

    ChatSessionView* removed = m_sessions.takeAt(index);
    if (removed)
    {
        m_chatPagesStack->removeWidget(removed);
        removed->deleteLater();
    }

    const int nextIdx = qBound(0, index >= m_sessions.size() ? m_sessions.size() - 1 : index, m_sessions.size() - 1);
    m_activeChatIndex = -1;
    switchToChat(nextIdx);
}

bool DzSketch2PosePane::hasAnyConnectedProvider() const
{
    for (const auto& p : m_settings.providers)
    {
        if (m_vault.effectiveCredential(p.id).hasAnySecret())
        {
            return true;
        }
    }
    return false;
}

void DzSketch2PosePane::addWelcomeCardIfNeeded(ChatSessionView* session)
{
    if (!session || hasAnyConnectedProvider())
    {
        return;
    }

    auto* card = new QFrame(session);
    card->setObjectName("AssistantBubble");
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(12, 10, 12, 10);
    lay->setSpacing(8);

    auto* titleLbl = new QLabel("Welcome to Sketch2Pose AI Host", card);
    titleLbl->setStyleSheet("color: #f0f6fc; font-size: 13px; font-weight: 700;");
    lay->addWidget(titleLbl);

    auto* descLbl = new QLabel(
        "Connect your AI account in one click below to turn any 2D sketch or photo into a posed DAZ figure. "
        "Offline local voice dictation (<b>Dictate</b> / <b>F9</b>) works out of the box.",
        card
    );
    descLbl->setWordWrap(true);
    descLbl->setStyleSheet("color: #c9d1d9; font-size: 11.5px;");
    lay->addWidget(descLbl);

    auto* recLbl = new QLabel(
        "<b>Recommended (lowest cost &amp; all vision models):</b> OpenRouter signs in with Google, GitHub, or Facebook "
        "and gives you Gemini, Claude, GPT, and Meta Llama from one small $5 prepaid balance.",
        card
    );
    recLbl->setWordWrap(true);
    recLbl->setStyleSheet("color: #93c5fd; font-size: 11px;");
    lay->addWidget(recLbl);

    auto* ssoRow = new QHBoxLayout();
    ssoRow->setSpacing(6);

    auto* openRouterBtn = new QPushButton("1-Click OpenRouter (Recommended)", card);
    openRouterBtn->setCursor(Qt::PointingHandCursor);
    openRouterBtn->setStyleSheet(
        "QPushButton { background-color: #2563eb; color: #ffffff; border: 1px solid #3b82f6; "
        "border-radius: 4px; padding: 6px 10px; font-size: 11.5px; font-weight: 700; }"
        "QPushButton:hover { background-color: #1d4ed8; }"
    );
    connect(openRouterBtn, &QPushButton::clicked, this, [this]() {
        m_oauthBroker->startSignIn(QStringLiteral("openrouter"), m_settings);
    });
    ssoRow->addWidget(openRouterBtn);

    auto* googleBtn = new QPushButton("Google (Gemini)", card);
    googleBtn->setObjectName("SmallHeaderBtn");
    googleBtn->setCursor(Qt::PointingHandCursor);
    connect(googleBtn, &QPushButton::clicked, this, [this]() {
        m_oauthBroker->startSignIn(QStringLiteral("gemini"), m_settings);
    });
    ssoRow->addWidget(googleBtn);

    auto* openAiBtn = new QPushButton("OpenAI", card);
    openAiBtn->setObjectName("SmallHeaderBtn");
    openAiBtn->setCursor(Qt::PointingHandCursor);
    connect(openAiBtn, &QPushButton::clicked, this, [this]() {
        m_oauthBroker->startSignIn(QStringLiteral("openai"), m_settings);
    });
    ssoRow->addWidget(openAiBtn);

    auto* ollamaBtn = new QPushButton("Local Ollama", card);
    ollamaBtn->setObjectName("SmallHeaderBtn");
    ollamaBtn->setCursor(Qt::PointingHandCursor);
    ollamaBtn->setToolTip("Switch directly to local offline Ollama (http://localhost:11434/v1)");
    connect(ollamaBtn, &QPushButton::clicked, this, [this]() {
        m_settings.activeProvider = QStringLiteral("custom");
        if (const ProviderEndpointConfig* p = m_settings.findProvider(QStringLiteral("custom")))
        {
            if (!p->defaultModel.isEmpty())
            {
                m_settings.activeModel = p->defaultModel;
            }
        }
        AgentSettingsStore::save(m_settings);
        refreshProviderCombo();
        refreshModelCombo();
        refreshUsageFooterText();
        if (m_welcomeCard)
        {
            m_welcomeCard->setVisible(false);
        }
        setBusyState(false, QStringLiteral("Using Local Ollama (http://localhost:11434/v1)"));
    });
    ssoRow->addWidget(ollamaBtn);
    ssoRow->addStretch(1);
    lay->addLayout(ssoRow);

    auto* linksLbl = new QLabel(
        "Need an account or credits first? "
        "<a href=\"https://openrouter.ai/credits\" style=\"color:#60a5fa;\">OpenRouter (Recommended)</a> &bull; "
        "<a href=\"https://aistudio.google.com/app/apikey\" style=\"color:#60a5fa;\">Google AI Studio</a> &bull; "
        "<a href=\"https://platform.openai.com/settings/organization/billing/overview\" style=\"color:#60a5fa;\">OpenAI Billing</a> &bull; "
        "<a href=\"https://llama.developer.meta.com/\" style=\"color:#60a5fa;\">Meta AI (Llama)</a> &bull; "
        "<a href=\"https://ollama.com/\" style=\"color:#60a5fa;\">Ollama (Free Offline)</a>",
        card
    );
    linksLbl->setOpenExternalLinks(true);
    linksLbl->setWordWrap(true);
    linksLbl->setStyleSheet("color: #8b949e; font-size: 11px;");
    lay->addWidget(linksLbl);

    auto* tipLbl = new QLabel(
        "Note: Consumer chat subscriptions (ChatGPT Plus, Google AI Ultra) do not cover desktop API access. "
        "Advanced manual API key setup is available in <b>Settings</b>.",
        card
    );
    tipLbl->setWordWrap(true);
    tipLbl->setStyleSheet("color: #6e7f94; font-size: 10.5px;");
    lay->addWidget(tipLbl);

    m_welcomeCard = card;
    session->addCardWidget(card);
}

void DzSketch2PosePane::bootstrapPythonInBackgroundIfNeeded()
{
    if (!m_pythonEnv || m_pythonBootstrapping || PythonEnvManager::isManagedVenvReady())
    {
        return;
    }
    if (PythonEnvManager::resolveSetupScriptPath().isEmpty())
    {
        return;
    }
    m_pythonBootstrapping = true;
    appendDiagLine(QStringLiteral("Initializing standalone S2P AI Host Python environment & local Whisper STT in background..."));
    QPointer<DzSketch2PosePane> self(this);
    m_pythonEnv->bootstrapEnvironmentAsync([self](bool ok, const QString& output) {
        if (!self)
        {
            return;
        }
        self->m_pythonBootstrapping = false;
        self->appendDiagLine(
            ok
                ? QStringLiteral("Standalone Python & local voice environment ready.")
                : QString("Background Python setup did not complete: %1").arg(output.left(240))
        );
    });
}

void DzSketch2PosePane::renderChatTabs()
{
    QLayoutItem* item = nullptr;
    while ((item = m_chatTabsRowLayout->takeAt(0)) != nullptr)
    {
        if (QWidget* w = item->widget())
        {
            w->deleteLater();
        }
        delete item;
    }

    for (int i = 0; i < m_sessions.size(); ++i)
    {
        const ChatSessionView* s = m_sessions[i];
        const bool isActive = (i == m_activeChatIndex);

        auto* pill = new QFrame(m_chatTabsRowWidget);
        pill->setStyleSheet(
            isActive
                ? "QFrame { background-color: #172a46; border: 1px solid #2f5d9f; border-radius: 4px; }"
                : "QFrame { background-color: #1c2430; border: 1px solid #263040; border-radius: 4px; }"
        );
        auto* ph = new QHBoxLayout(pill);
        ph->setContentsMargins(6, 1, 4, 1);
        ph->setSpacing(3);

        QString label = s->title().size() > 16 ? (s->title().left(14) + "..") : s->title();
        if (isActive && m_isBusy)
        {
            label = "[Busy] " + label;
        }
        if (s->isRecordingUsage())
        {
            label += QString(" | REC %1").arg(formatTokenShort(s->recordedTotalTokens()));
        }
        else if (s->sessionTokens() > 0)
        {
            label += QString(" | %1").arg(formatTokenShort(s->sessionTokens()));
        }

        auto* tabBtn = new QPushButton(label, pill);
        tabBtn->setCursor(Qt::PointingHandCursor);
        tabBtn->setStyleSheet("background: transparent; border: none; color: #e6edf3; font-size: 11px; padding: 1px 2px;");
        connect(tabBtn, &QPushButton::clicked, this, [this, i]() {
            switchToChat(i);
        });
        ph->addWidget(tabBtn);

        auto* closeBtn = new QPushButton("x", pill);
        closeBtn->setCursor(Qt::PointingHandCursor);
        closeBtn->setToolTip("Close chat tab");
        closeBtn->setStyleSheet("background: transparent; border: none; color: #6e7f94; font-size: 11px; padding: 0px 2px;");
        connect(closeBtn, &QPushButton::clicked, this, [this, i]() {
            closeChatAt(i);
        });
        ph->addWidget(closeBtn);

        m_chatTabsRowLayout->addWidget(pill);
    }
    m_chatTabsRowLayout->addStretch(1);
}

void DzSketch2PosePane::onToggleUsageRecording()
{
    ChatSessionView* s = activeSession();
    if (!s)
    {
        return;
    }

    if (!s->isRecordingUsage())
    {
        s->startUsageRecording();
        updateRecordUsageButtonVisual();
        renderChatTabs();
        s->addCardWidget(new ChatBubbleWidget(
            ChatBubbleWidget::Role::Assistant,
            "**Metric Recording Started** for this chat (`0` tokens so far).",
            QStringList(),
            s
        ));
    }
    else
    {
        const double sec = s->stopUsageRecording();
        updateRecordUsageButtonVisual();
        renderChatTabs();
        s->addCardWidget(new ChatBubbleWidget(
            ChatBubbleWidget::Role::Assistant,
            QString("**Metric Recording Stopped** (%1s): **%2** input + **%3** output = **%4 tokens** (Overall host total: **%5 tokens**).")
                .arg(QString::number(sec, 'f', 1))
                .arg(s->recordedPromptTokens())
                .arg(s->recordedCompletionTokens())
                .arg(s->recordedTotalTokens())
                .arg(m_overallTotalTokens),
            QStringList(),
            s
        ));
    }
}

void DzSketch2PosePane::updateRecordUsageButtonVisual()
{
    if (!m_recUsageBtn)
    {
        return;
    }
    const ChatSessionView* s = activeSession();
    if (s && s->isRecordingUsage())
    {
        m_recUsageBtn->setText(QString("Stop Rec (%1)").arg(formatTokenShort(s->recordedTotalTokens())));
        m_recUsageBtn->setStyleSheet(
            "background-color: #451a1f; color: #fca5a5; border: 1px solid #991b1b; "
            "border-radius: 4px; padding: 2px 8px; font-size: 11px; font-weight: 600;"
        );
    }
    else
    {
        m_recUsageBtn->setText("Rec Usage");
        m_recUsageBtn->setStyleSheet("");
    }
}

void DzSketch2PosePane::onToggleDiagnosticsDrawer()
{
    if (m_diagDrawer)
    {
        m_diagDrawer->setVisible(!m_diagDrawer->isVisible());
    }
}

void DzSketch2PosePane::onOpenConfigFolder()
{
    const QFileInfo fi(AgentSettingsStore::settingsFilePath());
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absolutePath()));
}

void DzSketch2PosePane::refreshProviderCombo()
{
    m_providerCombo->blockSignals(true);
    m_providerCombo->clear();
    int activeIdx = 0;
    for (int i = 0; i < m_settings.providers.size(); ++i)
    {
        const auto& p = m_settings.providers[i];
        const bool connected = m_vault.effectiveCredential(p.id).hasAnySecret();
        const QString label = connected ? QString("%1 *").arg(p.displayName) : p.displayName;
        m_providerCombo->addItem(label, p.id);
        if (p.id.compare(m_settings.activeProvider, Qt::CaseInsensitive) == 0)
        {
            activeIdx = i;
        }
    }
    m_providerCombo->setCurrentIndex(activeIdx);
    m_providerCombo->blockSignals(false);
}

void DzSketch2PosePane::refreshModelCombo()
{
    const ProviderEndpointConfig* prov = m_settings.findProvider(m_settings.activeProvider);
    if (!prov)
    {
        return;
    }
    const QString targetModel = m_settings.activeModel.isEmpty() ? prov->defaultModel : m_settings.activeModel;

    m_modelCombo->blockSignals(true);
    m_modelCombo->clear();
    if (!targetModel.isEmpty())
    {
        m_modelCombo->addItem(targetModel);
        m_modelCombo->setCurrentText(targetModel);
    }
    m_modelCombo->blockSignals(false);

    if (m_llmClient)
    {
        const ProviderCredential cred = m_vault.effectiveCredential(prov->id);
        QPointer<DzSketch2PosePane> self(this);
        m_llmClient->fetchModelDescriptors(*prov, cred, [self, targetModel](const QList<ModelDescriptor>& liveModels, const QString& statusText) {
            if (!self)
            {
                return;
            }
            if (liveModels.isEmpty())
            {
                if (!statusText.isEmpty())
                {
                    self->appendDiagLine(statusText);
                }
                return;
            }
            const QString currentId = LlmClient::selectedModelId(self->m_modelCombo);
            bool hasCurrent = false;
            bool hasTarget = false;
            for (const ModelDescriptor& m : liveModels)
            {
                if (m.id == currentId)
                {
                    hasCurrent = true;
                }
                if (m.id == targetModel)
                {
                    hasTarget = true;
                }
            }
            const QString chosen = hasCurrent
                ? currentId
                : (hasTarget ? targetModel : liveModels.first().id);
            LlmClient::populateAnnotatedModelCombo(self->m_modelCombo, liveModels, chosen);
            if (self->m_settings.activeModel != chosen)
            {
                self->m_settings.activeModel = chosen;
                AgentSettingsStore::save(self->m_settings);
                self->refreshUsageFooterText();
            }
        });
    }
}

void DzSketch2PosePane::refreshUsageFooterText()
{
    if (!m_usageStatusLabel)
    {
        return;
    }
    const int chatTok = activeSession() ? activeSession()->sessionTokens() : 0;
    QString line;
    if (!m_liveCreditsSuffix.isEmpty() && m_settings.activeProvider.compare("openrouter", Qt::CaseInsensitive) == 0)
    {
        line = QString("%1  |  Chat: %2 tok  (%3)")
            .arg(m_liveCreditsSuffix)
            .arg(chatTok)
            .arg(m_overallTotalTokens);
    }
    else
    {
        line = QString("%1 | %2 | Chat: %3 | All: %4 tok")
            .arg(m_settings.activeProvider, m_settings.activeModel)
            .arg(chatTok)
            .arg(m_overallTotalTokens);
    }
    m_usageStatusLabel->setText(line);
}

void DzSketch2PosePane::pollOpenRouterCredits()
{
    if (m_settings.activeProvider.compare("openrouter", Qt::CaseInsensitive) != 0)
    {
        return;
    }
    const ProviderCredential cred = m_vault.effectiveCredential("openrouter");
    if (!cred.hasAnySecret())
    {
        return;
    }
    QPointer<DzSketch2PosePane> self(this);
    m_llmClient->fetchOpenRouterCredits(cred, [self](bool ok, const QString& summary) {
        if (!self || !ok)
        {
            return;
        }
        self->m_liveCreditsSuffix = summary;
        self->refreshUsageFooterText();
    });
}

void DzSketch2PosePane::onProviderChanged(int index)
{
    if (index < 0 || index >= m_settings.providers.size())
    {
        return;
    }
    m_settings.activeProvider = m_settings.providers[index].id;
    m_settings.activeModel = m_settings.providers[index].defaultModel;
    AgentSettingsStore::save(m_settings);
    refreshModelCombo();
    refreshUsageFooterText();
    pollOpenRouterCredits();
}

void DzSketch2PosePane::onModelChanged(const QString&)
{
    const QString trimmed = LlmClient::selectedModelId(m_modelCombo);
    if (trimmed.isEmpty() || trimmed == m_settings.activeModel)
    {
        return;
    }
    m_settings.activeModel = trimmed;
    m_settings.autoModelRouting = false;
    if (ProviderEndpointConfig* p = m_settings.findProviderMutable(m_settings.activeProvider))
    {
        p->defaultModel = trimmed;
    }
    AgentSettingsStore::save(m_settings);
    refreshUsageFooterText();
}

void DzSketch2PosePane::onOpenSettings()
{
    AgentSettingsDialog dlg(m_settings, &m_vault, m_llmClient, m_mcpHub, m_pythonEnv, this);
    if (dlg.exec() == QDialog::Accepted)
    {
        m_settings = dlg.settings();
        AgentSettingsStore::save(m_settings);
        m_vault.reload();
        if (m_welcomeCard && hasAnyConnectedProvider())
        {
            m_welcomeCard->setVisible(false);
        }
        refreshProviderCombo();
        refreshModelCombo();
        refreshUsageFooterText();
        pollOpenRouterCredits();
        onReloadMcp();
    }
    else
    {
        m_vault.reload();
        if (m_welcomeCard && hasAnyConnectedProvider())
        {
            m_welcomeCard->setVisible(false);
        }
        refreshProviderCombo();
    }
}

void DzSketch2PosePane::onReloadMcp()
{
    const QStringList errs = m_mcpHub->reloadServers(m_settings.mcpServers);
    int enabledCount = 0;
    for (const auto& s : m_settings.mcpServers)
    {
        if (s.enabled)
        {
            ++enabledCount;
        }
    }
    const int running = m_mcpHub->activeServerCount();
    const int tools = m_mcpHub->allTools().size();

    m_statusDot->setState(running > 0 || enabledCount == 0
        ? StatusDotWidget::State::Ready
        : StatusDotWidget::State::Warning);
    m_headerStatusText->setText(QString("%1/%2 MCP | %3 tools").arg(running).arg(enabledCount).arg(tools));
    const QString tip = m_mcpHub->toolSummaryReport();
    m_headerStatusText->setToolTip(tip);
    m_statusDot->setToolTip(tip);

    appendDiagLine(QString("MCP reload complete: %1 stdio server(s), %2 total tools.").arg(running).arg(tools));
    for (const QString& e : errs)
    {
        appendDiagLine("MCP Warning: " + e);
    }
}

void DzSketch2PosePane::onPollSceneSelection()
{
    if (m_isBusy || !m_selectionBadge)
    {
        return;
    }
    const QString label = DazBridgeService::instance().activeFigureLabel();
    if (label.isEmpty())
    {
        m_selectionBadge->setVisible(false);
        return;
    }
    m_selectionBadge->setText(QString("Figure: %1").arg(label));
    m_selectionBadge->setToolTip(QString("Active figure: %1").arg(label));
    m_selectionBadge->setVisible(true);
}

DzSketch2PosePane::PoseAnnotationState DzSketch2PosePane::parseAnnotationArgs(const QJsonObject& args) const
{
    PoseAnnotationState ann;
    ann.sketchPath = args.value("sketch_path").toString();
    ann.keypoints = args.value("keypoints").toObject();
    ann.visibility = args.value("visibility").toObject();
    ann.framing = args.value("framing").toString().trimmed().toLower();
    ann.poseIntent = args.value("pose_intent").toObject();
    ann.depthHints = args.value("depth_hints").toObject();
    if (args.contains("yaw_deg") && args.value("yaw_deg").isDouble())
    {
        ann.hasYaw = true;
        ann.yawDeg = args.value("yaw_deg").toDouble();
    }
    if (args.contains("pitch_deg") && args.value("pitch_deg").isDouble())
    {
        ann.hasPitch = true;
        ann.pitchDeg = args.value("pitch_deg").toDouble();
    }
    ann.valid = (!ann.sketchPath.isEmpty() && !ann.keypoints.isEmpty());
    return ann;
}

QString DzSketch2PosePane::resolveLatestPoseDocumentPath() const
{
    if (!m_lastPoseDocPath.isEmpty() && QFileInfo::exists(m_lastPoseDocPath))
    {
        return m_lastPoseDocPath;
    }
    const QString docsDirPath =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/Sketch2Pose/pose_documents");
    const QString lastSession = docsDirPath + QStringLiteral("/last_session.json");
    if (QFileInfo::exists(lastSession))
    {
        return lastSession;
    }
    const QString reviewed = docsDirPath + QStringLiteral("/reviewed.json");
    if (QFileInfo::exists(reviewed))
    {
        return reviewed;
    }
    QDir docsDir(docsDirPath);
    const QFileInfoList files = docsDir.entryInfoList(
        QStringList() << QStringLiteral("*.json"),
        QDir::Files,
        QDir::Time
    );
    return files.isEmpty() ? QString() : files.first().absoluteFilePath();
}

void DzSketch2PosePane::solveAnnotationAndOpenEditor(const PoseAnnotationState& ann)
{
    if (!ann.valid)
    {
        return;
    }
    if (m_isBusy)
    {
        appendDiagLine("The 2D/3D Pose Editor will open as soon as the AI finishes its current turn.");
        if (m_activityStatusLabel)
        {
            m_activityStatusLabel->setText("Queued: Pose Editor opens when AI finishes");
        }
        auto fired = std::make_shared<bool>(false);
        auto openLater = [this, fired, ann]() {
            if (*fired)
            {
                return;
            }
            *fired = true;
            QTimer::singleShot(0, this, [this, ann]() {
                solveAnnotationAndOpenEditor(ann);
            });
        };
        connect(m_llmClient, &LlmClient::assistantReply, this, openLater, Qt::SingleShotConnection);
        connect(m_llmClient, &LlmClient::turnCancelled, this, openLater, Qt::SingleShotConnection);
        connect(m_llmClient, &LlmClient::errorOccurred, this, openLater, Qt::SingleShotConnection);
        return;
    }

    QJsonObject req{
        {"sketch_path", ann.sketchPath},
        {"keypoints", ann.keypoints},
        {"save_as", QStringLiteral("last")},
        {"rounds", 2}
    };
    if (!ann.visibility.isEmpty())
    {
        req["visibility"] = ann.visibility;
    }
    if (!ann.framing.isEmpty())
    {
        req["framing"] = ann.framing;
    }
    if (!ann.poseIntent.isEmpty())
    {
        req["pose_intent"] = ann.poseIntent;
    }
    if (!ann.depthHints.isEmpty())
    {
        req["depth_hints"] = ann.depthHints;
    }
    if (ann.hasYaw)
    {
        req["yaw_deg"] = ann.yawDeg;
    }
    if (ann.hasPitch)
    {
        req["pitch_deg"] = ann.pitchDeg;
    }

    setBusyState(true, QStringLiteral("Solving initial 3D pose locally..."));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QApplication::processEvents();
    const QJsonObject out = DazBridgeService::instance().executeCommand(QStringLiteral("solve_pose"), req);
    const QString shotPath = QDir::tempPath() + QStringLiteral("/sketch2pose_initial_solve.png");
    if (out.value("ok").toBool(false))
    {
        DazBridgeService::instance().executeCommand(
            QStringLiteral("render_viewport_preview"),
            QJsonObject{{"output_path", shotPath}}
        );
    }
    QApplication::restoreOverrideCursor();
    setBusyState(false);

    if (out.value("ok").toBool(false))
    {
        const QString docPath = out.value("document_saved_to").toString();
        if (!docPath.isEmpty())
        {
            m_lastPoseDocPath = docPath;
        }
        QList<QPair<QString, QString>> images;
        QFile shot(shotPath);
        if (shot.open(QIODevice::ReadOnly))
        {
            images.append({QStringLiteral("image/png"), QString::fromLatin1(shot.readAll().toBase64())});
        }
        if (ChatSessionView* s = activeSession())
        {
            auto* card = new McpToolCardWidget(
                QStringLiteral("sketch2pose__solve_pose"),
                QString::fromUtf8(QJsonDocument(req).toJson(QJsonDocument::Indented)),
                s
            );
            s->addCardWidget(card);
            card->markCompleted(QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact)), images);
        }
        if (!docPath.isEmpty())
        {
            reviewPoseDocument(docPath);
            return;
        }
    }

    appendDiagLine(QString("Initial 3D solve note: %1").arg(out.value("error").toString("Opening 2D/3D editor without live render.")));
    QJsonObject fallbackDoc{
        {"version", 1},
        {"sketch_path", ann.sketchPath},
        {"framing", ann.framing},
        {"keypoints", ann.keypoints},
        {"visibility", ann.visibility},
        {"pose_intent", ann.poseIntent},
        {"depth_hints", ann.depthHints},
        {"camera_initial", QJsonObject{
            {"yaw_deg", ann.hasYaw ? QJsonValue(ann.yawDeg) : QJsonValue()},
            {"pitch_deg", ann.hasPitch ? QJsonValue(ann.pitchDeg) : QJsonValue()}
        }}
    };
    KeypointEditorDialog dlg(QString(), fallbackDoc, QString(), QJsonObject(), this);
    if (dlg.exec() == QDialog::Accepted)
    {
        if (!dlg.documentPath().isEmpty())
        {
            m_lastPoseDocPath = dlg.documentPath();
        }
        recordAcceptedPoseSummary(dlg.documentPath(), dlg.finalDocument());
    }
}

void DzSketch2PosePane::onEditLatestKeypointsAndRotations()
{
    if (m_isBusy)
    {
        appendDiagLine("The 2D/3D Pose Editor will open as soon as the AI finishes its current turn.");
        if (m_activityStatusLabel)
        {
            m_activityStatusLabel->setText("Queued: editor opens when AI finishes (or click Stop)");
        }
        auto fired = std::make_shared<bool>(false);
        auto openLater = [this, fired]() {
            if (*fired)
            {
                return;
            }
            *fired = true;
            QTimer::singleShot(0, this, [this]() {
                onEditLatestKeypointsAndRotations();
            });
        };
        connect(m_llmClient, &LlmClient::assistantReply, this, openLater, Qt::SingleShotConnection);
        connect(m_llmClient, &LlmClient::turnCancelled, this, openLater, Qt::SingleShotConnection);
        connect(m_llmClient, &LlmClient::errorOccurred, this, openLater, Qt::SingleShotConnection);
        return;
    }
    const QString docPath = resolveLatestPoseDocumentPath();
    if (!docPath.isEmpty())
    {
        reviewPoseDocument(docPath);
        return;
    }
    if (m_lastAnnotation.valid)
    {
        solveAnnotationAndOpenEditor(m_lastAnnotation);
        return;
    }
    appendDiagLine(QStringLiteral("No pose session found yet. Attach a sketch or photo first."));
}

void DzSketch2PosePane::reviewPoseDocument(const QString& docPath)
{
    if (m_isBusy)
    {
        appendDiagLine("Wait for the current AI turn to finish before opening the pose editor.");
        return;
    }

    QString finalPath;
    QJsonObject finalDoc;
    QString err;
    m_lastPoseDocPath = docPath;
    if (!KeypointEditorDialog::openDocumentModal(docPath, this, &finalPath, &finalDoc, &err))
    {
        if (!err.isEmpty())
        {
            appendDiagLine(err);
        }
        return;
    }

    if (!finalPath.isEmpty())
    {
        m_lastPoseDocPath = finalPath;
    }
    recordAcceptedPoseSummary(finalPath, finalDoc);
}

void DzSketch2PosePane::recordAcceptedPoseSummary(const QString& docPath, const QJsonObject& doc)
{
    appendDiagLine(QString("Accepted & set 3D pose (saved to %1).").arg(docPath));
    const QString fig = doc.value("figure").toString();
    if (ChatSessionView* s = activeSession())
    {
        const QString msg = fig.isEmpty()
            ? QStringLiteral("Pose accepted and set in scene.")
            : QString("Pose accepted and set on **%1**.").arg(fig);
        s->addCardWidget(new ChatBubbleWidget(ChatBubbleWidget::Role::Assistant, msg, QStringList(), s));
    }
    setBusyState(false, QStringLiteral("Pose accepted — Ready"));
}

void DzSketch2PosePane::setBusyState(bool busy, const QString& statusText)
{
    m_isBusy = busy;
    DazBridgeService::instance().setInternalTurnActive(busy || m_pendingAutoOpen.valid);
    if (busy)
    {
        m_turnElapsed.start();
        if (!statusText.isEmpty())
        {
            m_currentBusyStepText = statusText;
        }
        m_busyTimer->start();

        m_sendOrStopBtn->setText("Stop");
        m_sendOrStopBtn->setStyleSheet(
            "background-color: #451a1f; color: #fca5a5; border: 1px solid #991b1b; "
            "border-radius: 4px; padding: 5px 15px; font-size: 11.5px; font-weight: 700;"
        );
        m_activityProgressBar->setVisible(true);
        onBusyTick();
    }
    else
    {
        m_busyTimer->stop();
        m_sendOrStopBtn->setText("Send");
        m_sendOrStopBtn->setStyleSheet("");
        m_activityProgressBar->setVisible(false);

        const QString idleMsg = statusText.isEmpty() ? QStringLiteral("Ready") : statusText;
        m_activityStatusLabel->setText(idleMsg);
        m_activityStatusLabel->setStyleSheet("color: #34d399; font-size: 11.5px; font-weight: 600;");
    }
    renderChatTabs();
}

void DzSketch2PosePane::onBusyTick()
{
    if (!m_isBusy)
    {
        return;
    }
    const double secs = m_turnElapsed.isValid() ? (m_turnElapsed.elapsed() / 1000.0) : 0.0;
    const QString step = m_currentBusyStepText.isEmpty() ? QStringLiteral("Working...") : m_currentBusyStepText;
    m_activityStatusLabel->setText(
        QString("Working: %1 (%2s)").arg(step, QString::number(secs, 'f', 1))
    );
    m_activityStatusLabel->setStyleSheet("color: #60a5fa; font-size: 11.5px; font-weight: 600;");

    if (m_activeThinking)
    {
        m_activeThinking->tickElapsed(m_currentBusyStepText);
    }
    if (m_activeTool)
    {
        m_activeTool->tickElapsed();
    }
}

void DzSketch2PosePane::onAttachFiles()
{
    QString initialDir = m_settings.lastAttachmentDir;
    if (initialDir.isEmpty() || !QDir(initialDir).exists())
    {
        initialDir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    }

    const QStringList paths = QFileDialog::getOpenFileNames(
        this,
        "Attach File(s) or Images",
        initialDir,
        "Images, Docs & Scripts (*.png *.jpg *.jpeg *.webp *.txt *.md *.json *.py *.dsa *.csv);;Images (*.png *.jpg *.jpeg *.webp);;All Files (*.*)"
    );
    if (paths.isEmpty())
    {
        return;
    }

    m_settings.lastAttachmentDir = QFileInfo(paths.first()).absolutePath();
    AgentSettingsStore::save(m_settings);

    for (const QString& p : paths)
    {
        if (!m_attachmentPaths.contains(p))
        {
            m_attachmentPaths.append(p);
        }
    }
    rebuildAttachmentChips();
}

bool DzSketch2PosePane::tryHandleClipboardImagePaste()
{
    const QClipboard* cb = QApplication::clipboard();
    if (!cb || !cb->mimeData() || !cb->mimeData()->hasImage())
    {
        return false;
    }
    const QImage img = qvariant_cast<QImage>(cb->mimeData()->imageData());
    if (img.isNull())
    {
        return false;
    }

    const QString tempDir = QDir::tempPath() + "/daz_ai_host_clips";
    QDir().mkpath(tempDir);
    const QString filePath = QString("%1/clipboard_%2.png")
        .arg(tempDir, QDateTime::currentDateTime().toString("HHmmss_zzz"));
    if (!img.save(filePath, "PNG"))
    {
        return false;
    }

    m_attachmentPaths.append(filePath);
    rebuildAttachmentChips();
    appendDiagLine("Attached clipboard image: " + QFileInfo(filePath).fileName());
    return true;
}

void DzSketch2PosePane::onCaptureViewportSnapshot()
{
    DzMainWindow* mw = dzApp ? dzApp->getInterface() : nullptr;
    DzViewportMgr* vpMgr = mw ? mw->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    if (!vp3d)
    {
        appendDiagLine("Snapshot error: No active 3D viewport found.");
        return;
    }

    const QImage img = vp3d->captureImage();
    if (img.isNull())
    {
        appendDiagLine("Snapshot error: Viewport captureImage() returned null.");
        return;
    }

    const QString tempDir = QDir::tempPath() + "/daz_ai_host_clips";
    QDir().mkpath(tempDir);
    const QString filePath = QString("%1/viewport_%2.png")
        .arg(tempDir, QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz"));
    if (!img.save(filePath, "PNG"))
    {
        appendDiagLine("Snapshot error: Failed to save PNG to " + filePath);
        return;
    }

    if (QClipboard* cb = QApplication::clipboard())
    {
        cb->setImage(img);
    }
    m_attachmentPaths.append(filePath);
    rebuildAttachmentChips();
    appendDiagLine("Captured viewport snapshot (copied to clipboard): " + QFileInfo(filePath).fileName());
}

void DzSketch2PosePane::onCopyActiveChat()
{
    ChatSessionView* s = activeSession();
    if (!s)
    {
        return;
    }
    const QString transcript = s->exportTranscriptText();
    if (transcript.isEmpty())
    {
        appendDiagLine("Copy Chat: Active chat has no messages yet.");
        return;
    }
    QApplication::clipboard()->setText(transcript);
    appendDiagLine(QString("Copied active chat transcript (%1 chars) to clipboard.").arg(transcript.size()));
}

void DzSketch2PosePane::rebuildAttachmentChips()
{
    QLayoutItem* item = nullptr;
    while ((item = m_attachmentChipsLayout->takeAt(0)) != nullptr)
    {
        if (QWidget* w = item->widget())
        {
            w->deleteLater();
        }
        delete item;
    }

    if (m_attachmentPaths.isEmpty())
    {
        m_attachmentChipsWidget->setVisible(false);
        m_attachmentChipsLayout->addStretch(1);
        return;
    }

    for (int i = 0; i < m_attachmentPaths.size(); ++i)
    {
        const QString path = m_attachmentPaths[i];
        const QFileInfo fi(path);
        const QString ext = fi.suffix().toLower();
        const bool isImg = (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp");

        auto* chip = new QFrame(m_attachmentChipsWidget);
        chip->setStyleSheet("QFrame { background-color: #16263d; border: 1px solid #263040; border-radius: 10px; }");
        chip->setToolTip(path);
        auto* ch = new QHBoxLayout(chip);
        ch->setContentsMargins(6, 2, 6, 2);
        ch->setSpacing(4);

        if (isImg)
        {
            QPixmap px(path);
            if (!px.isNull())
            {
                auto* thumb = new QLabel(chip);
                thumb->setPixmap(px.scaled(18, 18, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                thumb->setStyleSheet("border: none; background: transparent;");
                ch->addWidget(thumb);
            }
        }

        auto* nameLbl = new QLabel(fi.fileName(), chip);
        nameLbl->setStyleSheet("color: #60a5fa; font-size: 10.5px; border: none; background: transparent;");
        ch->addWidget(nameLbl);

        auto* rmBtn = new QPushButton("x", chip);
        rmBtn->setCursor(Qt::PointingHandCursor);
        rmBtn->setToolTip("Remove attachment");
        rmBtn->setStyleSheet("background: transparent; border: none; color: #9fb0c3; font-size: 11px; padding: 0px 2px;");
        connect(rmBtn, &QPushButton::clicked, this, [this, i]() {
            if (i >= 0 && i < m_attachmentPaths.size())
            {
                m_attachmentPaths.removeAt(i);
                rebuildAttachmentChips();
            }
        });
        ch->addWidget(rmBtn);

        m_attachmentChipsLayout->addWidget(chip);
    }

    m_attachmentChipsLayout->addStretch(1);
    m_attachmentChipsWidget->setVisible(true);
}

void DzSketch2PosePane::onToggleVoiceMode()
{
    const bool currentlyCloud = (m_settings.sttMode.compare("cloud", Qt::CaseInsensitive) == 0);
    m_settings.sttMode = currentlyCloud ? QStringLiteral("local") : QStringLiteral("cloud");
    AgentSettingsStore::save(m_settings);
    if (m_voiceBadgeBtn)
    {
        m_voiceBadgeBtn->setText(m_settings.sttMode == "cloud" ? "Voice: Cloud" : "Voice: Local");
    }
    appendDiagLine(QString("Switched voice dictation mode to: %1").arg(m_settings.sttMode));
}

void DzSketch2PosePane::onToggleDictate()
{
    if (m_voice->isRecording())
    {
        m_autoSendAfterDictation = false;
        m_voice->stopAndTranscribe(m_settings);
        return;
    }
    QString err;
    if (!m_voice->startRecording(&err))
    {
        appendDiagLine("Voice error: " + err);
        if (ChatSessionView* s = activeSession())
        {
            s->addCardWidget(new ChatBubbleWidget(
                ChatBubbleWidget::Role::Assistant,
                QString("**Voice Dictation Error:** %1").arg(err),
                QStringList(),
                s
            ));
        }
    }
}

void DzSketch2PosePane::onSendOrStop()
{
    if (m_isBusy)
    {
        m_llmClient->cancelActiveRequest();
        return;
    }

    if (m_voice->isRecording())
    {
        m_autoSendAfterDictation = true;
        m_voice->stopAndTranscribe(m_settings);
        return;
    }

    const QString prompt = m_promptEdit->toPlainText().trimmed();
    if (prompt.isEmpty() && m_attachmentPaths.isEmpty())
    {
        return;
    }

    const bool usingLocalOllama = (m_settings.activeProvider.compare("custom", Qt::CaseInsensitive) == 0);
    if (!usingLocalOllama && !m_vault.effectiveCredential(m_settings.activeProvider).hasAnySecret())
    {
        if (ChatSessionView* s = activeSession())
        {
            s->addCardWidget(new ChatBubbleWidget(
                ChatBubbleWidget::Role::Assistant,
                QString("**Please connect an AI account first:** Click **1-Click OpenRouter (Recommended)** (or Google / OpenAI / Local Ollama) in the Welcome card above, or open **Settings**."),
                QStringList(),
                s
            ));
        }
        return;
    }

    m_settings.activeModel = LlmClient::selectedModelId(m_modelCombo);
    AgentSettingsStore::save(m_settings);

    const QString effectivePrompt = prompt.isEmpty()
        ? QStringLiteral("Inspect the attached file(s) and carry out the appropriate action in DAZ Studio.")
        : prompt;

    const QStringList sentAttachments = m_attachmentPaths;
    if (ChatSessionView* s = activeSession())
    {
        s->addCardWidget(new ChatBubbleWidget(ChatBubbleWidget::Role::User, effectivePrompt, sentAttachments, s), 24);
        if (s->title().startsWith("Chat ") && !prompt.isEmpty())
        {
            s->setTitle(prompt.left(18).trimmed());
        }
    }

    m_promptEdit->clear();
    m_attachmentPaths.clear();
    rebuildAttachmentChips();

    m_activeThinking = nullptr;
    m_activeTool = nullptr;
    m_activeStream = nullptr;

    QString dispatchPrompt = effectivePrompt;
    if (!sentAttachments.isEmpty())
    {
        dispatchPrompt += QString("\n[Attached file path(s) for tool arguments such as sketch_path: %1]")
            .arg(sentAttachments.join(QStringLiteral(", ")));
    }
    if (m_selectionBadge && m_selectionBadge->isVisible())
    {
        dispatchPrompt = QString("[Active DAZ Studio Scene Context - %1]\n%2")
            .arg(m_selectionBadge->text(), dispatchPrompt);
    }

    setBusyState(true, QStringLiteral("Sending to AI model..."));
    m_llmClient->runPrompt(m_settings, dispatchPrompt, sentAttachments);
}

void DzSketch2PosePane::ensureThinkingCard(const QString& stepHint)
{
    if (m_activeThinking)
    {
        return;
    }
    if (ChatSessionView* s = activeSession())
    {
        m_activeThinking = new ThinkingCardWidget(stepHint, s);
        s->addCardWidget(m_activeThinking);
    }
}

void DzSketch2PosePane::finalizeThinkingCard(bool cancelled)
{
    if (!m_activeThinking)
    {
        return;
    }
    if (!m_activeThinking->finalize(cancelled))
    {
        m_activeThinking->setVisible(false);
        m_activeThinking->deleteLater();
    }
    m_activeThinking = nullptr;
}

void DzSketch2PosePane::finalizeStreamingBubble()
{
    m_activeStream = nullptr;
}

void DzSketch2PosePane::appendDiagLine(const QString& line)
{
    const QString ts = QDateTime::currentDateTime().toString("HH:mm:ss.zzz");
    const QString formatted = QString("[%1] %2").arg(ts, line);

    if (m_diagLogBox)
    {
        m_diagLogBox->appendPlainText(formatted);
        if (QScrollBar* sb = m_diagLogBox->verticalScrollBar())
        {
            sb->setValue(sb->maximum());
        }
    }

    const QString logDir = QDir(AgentSettingsStore::settingsDirPath()).filePath("logs");
    QDir().mkpath(logDir);
    QFile logFile(QDir(logDir).filePath("host_runtime.log"));
    if (logFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
    {
        logFile.write(formatted.toUtf8());
        logFile.write("\n");
    }
}
