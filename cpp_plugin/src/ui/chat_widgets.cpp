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

#include "ui/chat_widgets.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextCursor>
#include <QTimer>
#include <QVBoxLayout>

#include "ui/markdown_formatter.h"

// =============================================================================
// StatusDotWidget
// =============================================================================

StatusDotWidget::StatusDotWidget(QWidget* parent)
    : QFrame(parent)
{
    setFixedSize(9, 9);
    setState(State::Warning);
}

void StatusDotWidget::setState(State state)
{
    QString hex = QStringLiteral("#fbbf24");
    if (state == State::Ready)
    {
        hex = QStringLiteral("#34d399");
    }
    else if (state == State::Error)
    {
        hex = QStringLiteral("#f87171");
    }
    setStyleSheet(QString("background-color: %1; border-radius: 4px; border: none;").arg(hex));
}

// =============================================================================
// ChatBubbleWidget
// =============================================================================

ChatBubbleWidget::ChatBubbleWidget(
    Role role,
    const QString& initialMarkdown,
    const QStringList& attachments,
    QWidget* parent)
    : QFrame(parent)
    , m_isUser(role == Role::User)
    , m_rawMarkdown(initialMarkdown)
{
    const bool isUser = m_isUser;
    setObjectName(isUser ? "UserBubble" : "AssistantBubble");

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(10, 8, 10, 8);
    outer->setSpacing(5);

    auto* hdr = new QHBoxLayout();
    auto* roleLbl = new QLabel(isUser ? "You" : "AI Agent", this);
    roleLbl->setStyleSheet("color: #9fb0c3; font-size: 10.5px; font-weight: 600;");
    hdr->addWidget(roleLbl, 1);

    m_copyBtn = new QPushButton("Copy", this);
    m_copyBtn->setObjectName("SmallHeaderBtn");
    m_copyBtn->setCursor(Qt::PointingHandCursor);
    m_copyBtn->setToolTip("Copy message text to clipboard");
    connect(m_copyBtn, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_rawMarkdown);
        m_copyBtn->setText("Copied");
    });
    hdr->addWidget(m_copyBtn);
    outer->addLayout(hdr);

    m_bodyLabel = new QLabel(MarkdownFormatter::toHtml(m_rawMarkdown), this);
    m_bodyLabel->setWordWrap(true);
    m_bodyLabel->setTextFormat(Qt::RichText);
    m_bodyLabel->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    m_bodyLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_bodyLabel->setMinimumWidth(0);
    outer->addWidget(m_bodyLabel);

    if (!attachments.isEmpty())
    {
        auto* attRow = new QHBoxLayout();
        attRow->setSpacing(6);
        for (const QString& path : attachments)
        {
            QPixmap px(path);
            if (!px.isNull())
            {
                auto* imgLbl = new QLabel(this);
                imgLbl->setPixmap(px.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                imgLbl->setToolTip(path + "\n(Right-click to copy image)");
                imgLbl->setStyleSheet("border: 1px solid #2f5d9f; border-radius: 4px; padding: 2px; background: #0c1017;");
                imgLbl->setContextMenuPolicy(Qt::CustomContextMenu);
                connect(imgLbl, &QWidget::customContextMenuRequested, this, [imgLbl, px](const QPoint& pos) {
                    QMenu menu(imgLbl);
                    QAction* copyAct = menu.addAction("Copy Image");
                    if (menu.exec(imgLbl->mapToGlobal(pos)) == copyAct)
                    {
                        QApplication::clipboard()->setPixmap(px);
                    }
                });
                attRow->addWidget(imgLbl);
            }
            else
            {
                auto* fileLbl = new QLabel("[File] " + QFileInfo(path).fileName(), this);
                fileLbl->setStyleSheet("color: #93c5fd; font-size: 10.5px;");
                attRow->addWidget(fileLbl);
            }
        }
        attRow->addStretch(1);
        outer->addLayout(attRow);
    }
}

void ChatBubbleWidget::appendDelta(const QString& delta)
{
    if (delta.isEmpty())
    {
        return;
    }
    m_rawMarkdown += delta;
    m_bodyLabel->setText(MarkdownFormatter::toHtml(m_rawMarkdown));
}

// =============================================================================
// ThinkingCardWidget
// =============================================================================

ThinkingCardWidget::ThinkingCardWidget(const QString& initialStepHint, QWidget* parent)
    : QFrame(parent)
{
    setObjectName("ThinkingCard");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 5, 8, 6);
    layout->setSpacing(4);

    auto* hdrRow = new QHBoxLayout();
    hdrRow->setContentsMargins(0, 0, 0, 0);
    hdrRow->setSpacing(6);

    m_headerBtn = new QPushButton(QString("[Working] %1").arg(initialStepHint), this);
    m_headerBtn->setObjectName("ExpanderHeaderBtn");
    m_headerBtn->setCursor(Qt::PointingHandCursor);
    m_headerBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_headerBtn->setMinimumWidth(0);
    hdrRow->addWidget(m_headerBtn, 1);

    m_copyBtn = new QPushButton("Copy", this);
    m_copyBtn->setObjectName("SmallHeaderBtn");
    m_copyBtn->setCursor(Qt::PointingHandCursor);
    m_copyBtn->setToolTip("Copy thinking text to clipboard");
    connect(m_copyBtn, &QPushButton::clicked, this, [this]() {
        if (m_textBox)
        {
            QApplication::clipboard()->setText(m_textBox->toPlainText());
            m_copyBtn->setText("Copied");
        }
    });
    hdrRow->addWidget(m_copyBtn);
    layout->addLayout(hdrRow);

    m_textBox = new QPlainTextEdit(this);
    m_textBox->setObjectName("MonospaceDetail");
    m_textBox->setReadOnly(true);
    m_textBox->setMaximumHeight(175);
    m_textBox->setVisible(false);
    layout->addWidget(m_textBox);

    m_timer.start();

    connect(m_headerBtn, &QPushButton::clicked, this, [this]() {
        if (!hasThoughtContent())
        {
            return;
        }
        m_textBox->setVisible(!m_textBox->isVisible());
        const double secs = m_timer.isValid() ? (m_timer.elapsed() / 1000.0) : 0.0;
        updateHeaderLabel(m_active
            ? QString("streaming... %1s").arg(QString::number(secs, 'f', 1))
            : QString("%1s").arg(QString::number(secs, 'f', 1)));
    });
}

bool ThinkingCardWidget::hasThoughtContent() const
{
    return m_textBox && !m_textBox->toPlainText().trimmed().isEmpty();
}

QString ThinkingCardWidget::thoughtText() const
{
    return m_textBox ? m_textBox->toPlainText() : QString();
}

void ThinkingCardWidget::updateHeaderLabel(const QString& statusSuffix)
{
    const QString toggleTag = m_textBox->isVisible() ? QStringLiteral("[-]") : QStringLiteral("[+]");
    m_headerBtn->setText(QString("%1 Model Thinking (%2)").arg(toggleTag, statusSuffix));
}

void ThinkingCardWidget::appendDelta(const QString& delta)
{
    if (delta.isEmpty())
    {
        return;
    }
    const bool wasEmpty = !hasThoughtContent();
    if (wasEmpty && delta.trimmed().isEmpty())
    {
        return;
    }
    if (wasEmpty)
    {
        m_textBox->setVisible(true);
    }

    m_textBox->moveCursor(QTextCursor::End);
    m_textBox->insertPlainText(delta);
    if (QScrollBar* sb = m_textBox->verticalScrollBar())
    {
        sb->setValue(sb->maximum());
    }

    const double secs = m_timer.isValid() ? (m_timer.elapsed() / 1000.0) : 0.0;
    updateHeaderLabel(QString("streaming... %1s").arg(QString::number(secs, 'f', 1)));
}

void ThinkingCardWidget::tickElapsed(const QString& fallbackStepText)
{
    if (!m_active)
    {
        return;
    }
    const double secs = m_timer.isValid() ? (m_timer.elapsed() / 1000.0) : 0.0;
    if (hasThoughtContent())
    {
        updateHeaderLabel(QString("streaming... %1s").arg(QString::number(secs, 'f', 1)));
    }
    else
    {
        const QString step = fallbackStepText.isEmpty() ? QStringLiteral("Thinking...") : fallbackStepText;
        m_headerBtn->setText(QString("[Working] %1 (%2s)").arg(step, QString::number(secs, 'f', 1)));
    }
}

bool ThinkingCardWidget::finalize(bool cancelled)
{
    m_active = false;
    const double secs = m_timer.isValid() ? (m_timer.elapsed() / 1000.0) : 0.0;

    if (!hasThoughtContent() && !cancelled)
    {
        return false;
    }

    if (!hasThoughtContent() && cancelled)
    {
        m_headerBtn->setText(QString("[Stopped] Turn cancelled (%1s)").arg(QString::number(secs, 'f', 1)));
        return true;
    }

    updateHeaderLabel(cancelled ? QStringLiteral("stopped") : QString("%1s").arg(QString::number(secs, 'f', 1)));
    return true;
}

// =============================================================================
// McpToolCardWidget
// =============================================================================

McpToolCardWidget::McpToolCardWidget(
    const QString& toolName,
    const QString& argsJson,
    QWidget* parent)
    : QFrame(parent)
    , m_toolName(toolName)
    , m_argsJson(argsJson)
{
    setObjectName("ToolCard");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 5, 8, 6);
    layout->setSpacing(4);

    auto* hdrRow = new QHBoxLayout();
    hdrRow->setContentsMargins(0, 0, 0, 0);
    hdrRow->setSpacing(6);

    m_headerBtn = new QPushButton(QString("[-] [Running] MCP: %1").arg(m_toolName), this);
    m_headerBtn->setObjectName("ExpanderHeaderBtn");
    m_headerBtn->setCursor(Qt::PointingHandCursor);
    m_headerBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_headerBtn->setMinimumWidth(0);
    hdrRow->addWidget(m_headerBtn, 1);

    m_copyBtn = new QPushButton("Copy", this);
    m_copyBtn->setObjectName("SmallHeaderBtn");
    m_copyBtn->setCursor(Qt::PointingHandCursor);
    m_copyBtn->setToolTip("Copy tool args and output to clipboard");
    connect(m_copyBtn, &QPushButton::clicked, this, [this]() {
        if (m_detailBox)
        {
            QApplication::clipboard()->setText(QString("[%1]\n%2").arg(m_toolName, m_detailBox->toPlainText()));
            m_copyBtn->setText("Copied");
        }
    });
    hdrRow->addWidget(m_copyBtn);
    layout->addLayout(hdrRow);

    m_bodyWrap = new QWidget(this);
    m_bodyWrap->setVisible(true);
    auto* bodyLayout = new QVBoxLayout(m_bodyWrap);
    bodyLayout->setContentsMargins(0, 2, 0, 0);
    bodyLayout->setSpacing(4);

    m_detailBox = new QPlainTextEdit(m_bodyWrap);
    m_detailBox->setObjectName("MonospaceDetail");
    m_detailBox->setReadOnly(true);
    m_detailBox->setMaximumHeight(180);
    m_detailBox->setPlainText(QString("Args:\n%1\n\nOutput:\nRunning...").arg(m_argsJson));
    bodyLayout->addWidget(m_detailBox);
    layout->addWidget(m_bodyWrap);

    auto* imageContainer = new QWidget(this);
    m_imageLayout = new QVBoxLayout(imageContainer);
    m_imageLayout->setContentsMargins(0, 2, 0, 0);
    m_imageLayout->setSpacing(4);
    layout->addWidget(imageContainer);

    m_timer.start();

    connect(m_headerBtn, &QPushButton::clicked, this, [this]() {
        const bool nextVis = !m_bodyWrap->isVisible();
        m_bodyWrap->setVisible(nextVis);
        QString label = m_headerBtn->text();
        if (label.startsWith("[+]") || label.startsWith("[-]"))
        {
            label.replace(0, 3, nextVis ? QStringLiteral("[-]") : QStringLiteral("[+]"));
            m_headerBtn->setText(label);
        }
    });
}

void McpToolCardWidget::tickElapsed()
{
    if (m_completed)
    {
        return;
    }
    const double secs = m_timer.isValid() ? (m_timer.elapsed() / 1000.0) : 0.0;
    const QString toggle = m_bodyWrap->isVisible() ? QStringLiteral("[-]") : QStringLiteral("[+]");
    m_headerBtn->setText(
        QString("%1 [Running] MCP: %2 (%3s)").arg(toggle, m_toolName, QString::number(secs, 'f', 1))
    );
}

void McpToolCardWidget::markCompleted(
    const QString& resultText,
    const QList<QPair<QString, QString>>& images)
{
    m_completed = true;
    const double secs = m_timer.isValid() ? (m_timer.elapsed() / 1000.0) : 0.0;
    const QString toggle = m_bodyWrap->isVisible() ? QStringLiteral("[-]") : QStringLiteral("[+]");
    m_headerBtn->setText(
        QString("%1 [Done] MCP: %2 (%3s)").arg(toggle, m_toolName, QString::number(secs, 'f', 1))
    );
    m_detailBox->setPlainText(QString("Args:\n%1\n\nOutput:\n%2").arg(m_argsJson, resultText));

    for (const auto& imgPair : images)
    {
        const QByteArray raw = QByteArray::fromBase64(imgPair.second.toLatin1());
        QPixmap px;
        if (px.loadFromData(raw))
        {
            auto* imgBtn = new QPushButton(this);
            imgBtn->setCursor(Qt::PointingHandCursor);
            imgBtn->setToolTip("Left-click for full-resolution preview | Right-click to copy image");
            const int targetW = qMax(140, qMin(260, width() - 48));
            const QPixmap scaled = px.scaledToWidth(targetW, Qt::SmoothTransformation);
            imgBtn->setIcon(QIcon(scaled));
            imgBtn->setIconSize(scaled.size());
            imgBtn->setMinimumWidth(0);
            imgBtn->setMaximumSize(scaled.width() + 10, scaled.height() + 10);
            imgBtn->setStyleSheet("background-color: #0c1017; border: 1px solid #263040; border-radius: 4px; padding: 3px;");
            imgBtn->setContextMenuPolicy(Qt::CustomContextMenu);

            const QString toolTitle = m_toolName;
            auto openPreviewDialog = [this, px, toolTitle]() {
                QDialog viewer(this);
                viewer.setWindowTitle(QString("Preview - %1").arg(toolTitle));
                viewer.resize(qMin(1100, px.width() + 40), qMin(820, px.height() + 80));
                auto* vl = new QVBoxLayout(&viewer);
                auto* lbl = new QLabel(&viewer);
                lbl->setAlignment(Qt::AlignCenter);
                lbl->setPixmap(px.scaled(viewer.size() - QSize(30, 70), Qt::KeepAspectRatio, Qt::SmoothTransformation));
                lbl->setContextMenuPolicy(Qt::CustomContextMenu);
                QObject::connect(lbl, &QWidget::customContextMenuRequested, &viewer, [lbl, px](const QPoint& pos) {
                    QMenu menu(lbl);
                    QAction* copyAct = menu.addAction("Copy Image");
                    if (menu.exec(lbl->mapToGlobal(pos)) == copyAct)
                    {
                        QApplication::clipboard()->setPixmap(px);
                    }
                });
                vl->addWidget(lbl, 1);

                auto* btnRow = new QHBoxLayout();
                btnRow->addStretch(1);
                auto* copyImgBtn = new QPushButton("Copy Image", &viewer);
                copyImgBtn->setCursor(Qt::PointingHandCursor);
                QObject::connect(copyImgBtn, &QPushButton::clicked, &viewer, [copyImgBtn, px]() {
                    QApplication::clipboard()->setPixmap(px);
                    copyImgBtn->setText("Copied!");
                });
                btnRow->addWidget(copyImgBtn);
                auto* closeBtn = new QPushButton("Close", &viewer);
                QObject::connect(closeBtn, &QPushButton::clicked, &viewer, &QDialog::accept);
                btnRow->addWidget(closeBtn);
                vl->addLayout(btnRow);
                viewer.exec();
            };

            connect(imgBtn, &QPushButton::clicked, this, openPreviewDialog);
            connect(imgBtn, &QWidget::customContextMenuRequested, this, [imgBtn, px, openPreviewDialog](const QPoint& pos) {
                QMenu menu(imgBtn);
                QAction* copyAct = menu.addAction("Copy Image");
                QAction* openAct = menu.addAction("Open Full-Resolution Preview");
                QAction* chosen = menu.exec(imgBtn->mapToGlobal(pos));
                if (chosen == copyAct)
                {
                    QApplication::clipboard()->setPixmap(px);
                }
                else if (chosen == openAct)
                {
                    openPreviewDialog();
                }
            });
            m_imageLayout->addWidget(imgBtn);
        }
    }
}

void McpToolCardWidget::markStopped()
{
    m_completed = true;
    const QString toggle = m_bodyWrap->isVisible() ? QStringLiteral("[-]") : QStringLiteral("[+]");
    m_headerBtn->setText(QString("%1 [Stopped] MCP: %2").arg(toggle, m_toolName));
}

// =============================================================================
// ChatSessionView
// =============================================================================

ChatSessionView::ChatSessionView(const QString& chatId, const QString& title, QWidget* parent)
    : QScrollArea(parent)
    , m_chatId(chatId)
    , m_title(title)
{
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setMinimumWidth(0);

    m_container = new QWidget(this);
    m_container->setMinimumWidth(0);
    m_container->setStyleSheet("background-color: #0f141b;");
    m_layout = new QVBoxLayout(m_container);
    m_layout->setContentsMargins(8, 8, 8, 8);
    m_layout->setSpacing(8);
    m_layout->addStretch(1);

    setWidget(m_container);
}

void ChatSessionView::recordTokenUsage(int promptTok, int completionTok, int totalTok)
{
    m_sessionTokens += totalTok;
    if (m_isRecordingUsage)
    {
        m_recordedPromptTokens += promptTok;
        m_recordedCompletionTokens += completionTok;
        m_recordedTotalTokens += totalTok;
    }
}

void ChatSessionView::startUsageRecording()
{
    m_isRecordingUsage = true;
    m_recordedPromptTokens = 0;
    m_recordedCompletionTokens = 0;
    m_recordedTotalTokens = 0;
    m_recordTimer.start();
}

double ChatSessionView::stopUsageRecording()
{
    m_isRecordingUsage = false;
    return m_recordTimer.isValid() ? (m_recordTimer.elapsed() / 1000.0) : 0.0;
}

void ChatSessionView::resetSession()
{
    m_history = LlmConversationSnapshot();
    m_sessionTokens = 0;
    m_isRecordingUsage = false;
    m_recordedPromptTokens = 0;
    m_recordedCompletionTokens = 0;
    m_recordedTotalTokens = 0;

    QLayoutItem* child = nullptr;
    while (m_layout->count() > 1 && (child = m_layout->takeAt(0)) != nullptr)
    {
        if (QWidget* w = child->widget())
        {
            w->deleteLater();
        }
        delete child;
    }
}

void ChatSessionView::addCardWidget(QWidget* widget, int leftIndentPx)
{
    if (!widget)
    {
        return;
    }
    if (leftIndentPx > 0)
    {
        auto* wrap = new QWidget(m_container);
        auto* hl = new QHBoxLayout(wrap);
        hl->setContentsMargins(leftIndentPx, 0, 0, 0);
        hl->addWidget(widget);
        m_layout->insertWidget(m_layout->count() - 1, wrap);
    }
    else
    {
        widget->setParent(m_container);
        m_layout->insertWidget(m_layout->count() - 1, widget);
    }
    scrollToBottom();
}

void ChatSessionView::scrollToBottom()
{
    QTimer::singleShot(15, this, [this]() {
        if (QScrollBar* sb = verticalScrollBar())
        {
            sb->setValue(sb->maximum());
        }
    });
}

QString McpToolCardWidget::detailText() const
{
    return m_detailBox ? m_detailBox->toPlainText() : QString();
}

QString ChatSessionView::exportTranscriptText() const
{
    QStringList blocks;
    if (!m_layout)
    {
        return QString();
    }
    for (int i = 0; i < m_layout->count(); ++i)
    {
        QWidget* w = m_layout->itemAt(i) ? m_layout->itemAt(i)->widget() : nullptr;
        if (!w)
        {
            continue;
        }
        if (auto* bubble = qobject_cast<ChatBubbleWidget*>(w))
        {
            const QString roleLabel = bubble->isUserRole() ? QStringLiteral("You") : QStringLiteral("AI Agent");
            blocks.append(QString("=== %1 ===\n%2").arg(roleLabel, bubble->rawMarkdown().trimmed()));
            continue;
        }
        if (auto* nestedBubble = w->findChild<ChatBubbleWidget*>())
        {
            const QString roleLabel = nestedBubble->isUserRole() ? QStringLiteral("You") : QStringLiteral("AI Agent");
            blocks.append(QString("=== %1 ===\n%2").arg(roleLabel, nestedBubble->rawMarkdown().trimmed()));
            continue;
        }
        if (auto* thinking = qobject_cast<ThinkingCardWidget*>(w))
        {
            if (thinking->hasThoughtContent())
            {
                blocks.append(QString("--- Model Thinking ---\n%1").arg(thinking->thoughtText().trimmed()));
            }
            continue;
        }
        if (auto* tool = qobject_cast<McpToolCardWidget*>(w))
        {
            blocks.append(QString("--- MCP Tool ---\n%1").arg(tool->detailText().trimmed()));
            continue;
        }
    }
    return blocks.join(QStringLiteral("\n\n"));
}
