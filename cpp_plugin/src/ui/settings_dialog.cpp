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

#include "ui/settings_dialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QTextEdit>
#include <QUrl>
#include <QVBoxLayout>

#include "host/credential_vault.h"
#include "host/llm_client.h"
#include "host/mcp_hub.h"
#include "host/oauth_broker.h"
#include "host/python_env_manager.h"
#include "ui/host_theme.h"

namespace {

QFrame* createCard(QWidget* parent, const QString& title, QVBoxLayout** outBody)
{
    auto* card = new QFrame(parent);
    card->setObjectName("SettingsCard");
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(10);

    auto* heading = new QLabel(title, card);
    heading->setObjectName("CardTitle");
    layout->addWidget(heading);

    *outBody = layout;
    return card;
}

} // namespace

AgentSettingsDialog::AgentSettingsDialog(
    const AgentSettings& settings,
    CredentialVault* vault,
    LlmClient* llmClient,
    McpHub* mcpHub,
    PythonEnvManager* pythonEnv,
    QWidget* parent)
    : QDialog(parent)
    , m_settings(settings)
    , m_vault(vault)
    , m_llmClient(llmClient)
    , m_mcpHub(mcpHub)
    , m_pythonEnv(pythonEnv)
{
    setWindowTitle("Sketch2Pose AI Host - Settings");
    resize(900, 760);
    setStyleSheet(HostTheme::dialogStyleSheet());

    m_oauthBroker = new LoopbackOAuthBroker(m_vault, this);
    connect(m_oauthBroker, &LoopbackOAuthBroker::signInProgress, this, [this](const QString& msg) {
        m_footerStatusLabel->setText(msg);
    });
    connect(m_oauthBroker, &LoopbackOAuthBroker::signInSucceeded, this, [this](const QString& providerId, const QString& label) {
        m_footerStatusLabel->setText(QString("Signed in to '%1' as %2.").arg(providerId, label));
        const int idx = m_defaultProviderCombo->findData(providerId);
        if (idx >= 0)
        {
            m_defaultProviderCombo->setCurrentIndex(idx);
        }
        refreshStatusBanners();
        onRefreshSpendClicked();
        populateModelsForActiveProvider();
        QMessageBox::information(this, "Sign-In Complete", QString("Connected %1:\n%2").arg(providerId, label));
    });
    connect(m_oauthBroker, &LoopbackOAuthBroker::signInFailed, this, [this](const QString& providerId, const QString& err) {
        m_footerStatusLabel->setText(QString("Sign-in failed for '%1'.").arg(providerId));
        QMessageBox::warning(this, "Browser Sign-In Failed", err);
    });

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(10);

    auto* tabs = new QTabWidget(this);
    root->addWidget(tabs, 1);

    // =========================================================================
    // TAB 1: Accounts & Models
    // =========================================================================
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* accountsContainer = new QWidget(scroll);
    auto* accountsLayout = new QVBoxLayout(accountsContainer);
    accountsLayout->setContentsMargins(8, 8, 8, 8);
    accountsLayout->setSpacing(12);

    QVBoxLayout* card1 = nullptr;
    accountsLayout->addWidget(createCard(accountsContainer, "1-Click Browser Sign-In (Recommended: OpenRouter)", &card1));

    m_configuredSummaryBanner = new QLabel("Configured Providers: Checking...", accountsContainer);
    m_configuredSummaryBanner->setObjectName("GreenBanner");
    m_configuredSummaryBanner->setWordWrap(true);
    card1->addWidget(m_configuredSummaryBanner);

    m_signedInAccountsLabel = new QLabel("Signed in as: None yet", accountsContainer);
    m_signedInAccountsLabel->setObjectName("GreenInline");
    m_signedInAccountsLabel->setWordWrap(true);
    card1->addWidget(m_signedInAccountsLabel);

    auto* ssoHint = new QLabel(
        "Recommended: Sign in with OpenRouter (Google, GitHub, or Facebook) for one-click access to Gemini, Claude, GPT, and Meta Llama models at low pay-as-you-go cost.\n"
        "Note: Consumer chat plans (Google AI Ultra, ChatGPT Plus, Claude Pro) do not cover desktop API calls - "
        "OpenRouter needs only a small $5 prepaid balance, or choose Local Ollama to run free & offline.",
        accountsContainer
    );
    ssoHint->setObjectName("MutedNote");
    ssoHint->setWordWrap(true);
    card1->addWidget(ssoHint);

    auto* ssoRow = new QHBoxLayout();
    auto* openRouterSsoBtn = new QPushButton("1-Click Sign in with OpenRouter (Recommended)", accountsContainer);
    openRouterSsoBtn->setObjectName("PrimaryButton");
    auto* googleSsoBtn = new QPushButton("Sign in with Google (Gemini)", accountsContainer);
    auto* openAiSsoBtn = new QPushButton("Sign in with ChatGPT / OpenAI", accountsContainer);
    ssoRow->addWidget(openRouterSsoBtn);
    ssoRow->addWidget(googleSsoBtn);
    ssoRow->addWidget(openAiSsoBtn);
    ssoRow->addStretch();
    card1->addLayout(ssoRow);

    auto* portalHint = new QLabel("Need an account or credits first? Open your provider portal:", accountsContainer);
    portalHint->setObjectName("MutedNote");
    card1->addWidget(portalHint);

    auto* linksRow = new QHBoxLayout();
    auto* linkOpenRouterBtn = new QPushButton("OpenRouter Credits", accountsContainer);
    auto* linkGoogleBtn = new QPushButton("Google AI Studio", accountsContainer);
    auto* linkOpenAiBtn = new QPushButton("OpenAI Billing", accountsContainer);
    auto* linkMetaBtn = new QPushButton("Meta AI (Llama)", accountsContainer);
    auto* linkOllamaBtn = new QPushButton("Local Ollama (Free)", accountsContainer);
    linksRow->addWidget(linkOpenRouterBtn);
    linksRow->addWidget(linkGoogleBtn);
    linksRow->addWidget(linkOpenAiBtn);
    linksRow->addWidget(linkMetaBtn);
    linksRow->addWidget(linkOllamaBtn);
    linksRow->addStretch();
    card1->addLayout(linksRow);

    QVBoxLayout* card2 = nullptr;
    accountsLayout->addWidget(createCard(accountsContainer, "Active Service & Model Selection", &card2));

    auto* activeForm = new QFormLayout();
    activeForm->setSpacing(8);

    m_defaultProviderCombo = new QComboBox(accountsContainer);
    for (const auto& p : m_settings.providers)
    {
        m_defaultProviderCombo->addItem(QString("%1  -  %2").arg(p.id, p.displayName), p.id);
    }
    activeForm->addRow("Default Provider:", m_defaultProviderCombo);

    auto* modelRow = new QHBoxLayout();
    m_defaultModelCombo = new QComboBox(accountsContainer);
    m_defaultModelCombo->setEditable(true);
    auto* refreshModelsBtn = new QPushButton("Refresh Models", accountsContainer);
    modelRow->addWidget(m_defaultModelCombo, 1);
    modelRow->addWidget(refreshModelsBtn);
    activeForm->addRow("Default Model:", modelRow);
    card2->addLayout(activeForm);

    auto* testRow = new QHBoxLayout();
    auto* testActiveBtn = new QPushButton("Test Active Connection", accountsContainer);
    auto* testAllBtn = new QPushButton("Test All Configured", accountsContainer);
    auto* refreshSpendBtn = new QPushButton("Refresh Usage & Spend", accountsContainer);
    m_advancedToggleBtn = new QPushButton("Advanced: Manual API Keys & Routing...", accountsContainer);
    m_advancedToggleBtn->setCheckable(true);
    m_advancedToggleBtn->setChecked(false);
    testRow->addWidget(testActiveBtn);
    testRow->addWidget(testAllBtn);
    testRow->addWidget(refreshSpendBtn);
    testRow->addStretch();
    testRow->addWidget(m_advancedToggleBtn);
    card2->addLayout(testRow);

    QVBoxLayout* card3 = nullptr;
    m_advancedCard = createCard(accountsContainer, "Advanced: Manual API Keys & Model Routing", &card3);
    m_advancedCard->setVisible(false);
    accountsLayout->addWidget(m_advancedCard);

    m_autoRoutingCheck = new QCheckBox(
        "Enable Auto Model Router (Fast model for quick Q&A, Reasoning model for complex tool workflows)",
        m_advancedCard
    );
    m_autoRoutingCheck->setChecked(m_settings.autoModelRouting);
    card3->addWidget(m_autoRoutingCheck);

    auto* autoForm = new QFormLayout();
    autoForm->setSpacing(8);
    m_autoFastModelCombo = new QComboBox(m_advancedCard);
    m_autoFastModelCombo->setEditable(true);
    m_autoReasoningModelCombo = new QComboBox(m_advancedCard);
    m_autoReasoningModelCombo->setEditable(true);
    autoForm->addRow("Auto Fast Model:", m_autoFastModelCombo);
    autoForm->addRow("Auto Reasoning Model:", m_autoReasoningModelCombo);
    card3->addLayout(autoForm);

    auto* quickServiceRow = new QHBoxLayout();
    quickServiceRow->addWidget(new QLabel("Manual Provider Setup:", m_advancedCard));
    m_quickServiceCombo = new QComboBox(m_advancedCard);
    m_quickServiceCombo->addItem("OpenRouter (Recommended - All Models)", "openrouter");
    m_quickServiceCombo->addItem("Google AI (Gemini)", "gemini");
    m_quickServiceCombo->addItem("OpenAI / ChatGPT", "openai");
    m_quickServiceCombo->addItem("Anthropic Claude", "anthropic");
    m_quickServiceCombo->addItem("Meta Llama API", "meta");
    m_quickServiceCombo->addItem("Local Ollama (Free & Offline)", "custom");
    quickServiceRow->addWidget(m_quickServiceCombo, 1);
    card3->addLayout(quickServiceRow);

    m_quickStepsLabel = new QLabel(m_advancedCard);
    m_quickStepsLabel->setWordWrap(true);
    card3->addWidget(m_quickStepsLabel);

    auto* quickLinksRow = new QHBoxLayout();
    m_openKeysBtn = new QPushButton("1. Open API Keys Page", m_advancedCard);
    m_openBillingBtn = new QPushButton("2. Open Billing / Credits", m_advancedCard);
    m_quickSsoBtn = new QPushButton("Or 1-Click Browser Sign-In", m_advancedCard);
    quickLinksRow->addWidget(m_openKeysBtn);
    quickLinksRow->addWidget(m_openBillingBtn);
    quickLinksRow->addWidget(m_quickSsoBtn);
    quickLinksRow->addStretch();
    card3->addLayout(quickLinksRow);

    m_quickVaultStatusLabel = new QLabel(m_advancedCard);
    m_quickVaultStatusLabel->setObjectName("GreenInline");
    card3->addWidget(m_quickVaultStatusLabel);

    auto* pasteKeyRow = new QHBoxLayout();
    pasteKeyRow->addWidget(new QLabel("Paste API Key (saved encrypted):", m_advancedCard));
    m_quickApiKeyEdit = new QLineEdit(m_advancedCard);
    m_quickApiKeyEdit->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    m_quickApiKeyEdit->setPlaceholderText("Leave blank to keep existing signed-in credential");
    auto* testActivateBtn = new QPushButton("Test & Activate", m_advancedCard);
    testActivateBtn->setObjectName("PrimaryButton");
    auto* clearKeyBtn = new QPushButton("Clear", m_advancedCard);
    pasteKeyRow->addWidget(m_quickApiKeyEdit, 1);
    pasteKeyRow->addWidget(testActivateBtn);
    pasteKeyRow->addWidget(clearKeyBtn);
    card3->addLayout(pasteKeyRow);

    accountsLayout->addStretch();
    scroll->setWidget(accountsContainer);
    tabs->addTab(scroll, "Accounts && Models");

    // =========================================================================
    // TAB 2: MCP & Python (Managed S2P AI Host Python Environment + mcp.json)
    // =========================================================================
    auto* mcpTab = new QWidget(this);
    auto* mcpRoot = new QVBoxLayout(mcpTab);
    mcpRoot->setContentsMargins(10, 10, 10, 10);
    mcpRoot->setSpacing(8);

    QVBoxLayout* pyCard = nullptr;
    mcpRoot->addWidget(createCard(mcpTab, "Standalone Sketch2Pose AI Host Python Environment (run_python_script & Python MCPs)", &pyCard));

    auto* pyRow = new QHBoxLayout();
    m_pythonStatusLabel = new QLabel(PythonEnvManager::statusSummary(), mcpTab);
    m_pythonStatusLabel->setObjectName("GreenInline");
    m_pythonStatusLabel->setWordWrap(true);
    pyRow->addWidget(m_pythonStatusLabel, 1);

    m_setupPythonBtn = new QPushButton("Setup / Repair Python Env", mcpTab);
    pyRow->addWidget(m_setupPythonBtn);
    pyCard->addLayout(pyRow);

    auto* mcpTopNote = new QLabel(
        QString("Standard mcp.json configuration (add any third-party or custom MCP servers - saved at %1):")
            .arg(AgentSettingsStore::mcpJsonFilePath()),
        mcpTab
    );
    mcpTopNote->setObjectName("MutedNote");
    mcpTopNote->setWordWrap(true);
    mcpRoot->addWidget(mcpTopNote);

    auto* mcpSplit = new QHBoxLayout();
    mcpSplit->setSpacing(10);

    auto* mcpLeft = new QVBoxLayout();
    m_mcpJsonEditor = new QPlainTextEdit(mcpTab);
    m_mcpJsonEditor->setStyleSheet("font-family: 'Consolas', 'Cascadia Code', monospace; font-size: 12px;");
    m_mcpJsonEditor->setPlainText(QString::fromUtf8(QJsonDocument(m_settings.toMcpServersJson()).toJson(QJsonDocument::Indented)));
    mcpLeft->addWidget(m_mcpJsonEditor, 1);

    auto* mcpBtnRow = new QHBoxLayout();
    auto* importJsonBtn = new QPushButton("Import mcp.json...", mcpTab);
    auto* applyReloadBtn = new QPushButton("Apply mcp.json && Reload", mcpTab);
    applyReloadBtn->setObjectName("PrimaryButton");
    mcpBtnRow->addWidget(importJsonBtn);
    mcpBtnRow->addWidget(applyReloadBtn);
    mcpBtnRow->addStretch();
    mcpLeft->addLayout(mcpBtnRow);
    mcpSplit->addLayout(mcpLeft, 3);

    auto* mcpRight = new QVBoxLayout();
    mcpRight->addWidget(new QLabel("Discovered Tools Summary:", mcpTab));
    m_mcpToolsSummary = new QTextEdit(mcpTab);
    m_mcpToolsSummary->setReadOnly(true);
    mcpRight->addWidget(m_mcpToolsSummary, 2);

    auto* diagHeader = new QHBoxLayout();
    diagHeader->addWidget(new QLabel("Live Diagnostics:", mcpTab), 1);
    auto* refreshDiagBtn = new QPushButton("Refresh", mcpTab);
    diagHeader->addWidget(refreshDiagBtn);
    mcpRight->addLayout(diagHeader);

    m_diagnosticsText = new QTextEdit(mcpTab);
    m_diagnosticsText->setReadOnly(true);
    mcpRight->addWidget(m_diagnosticsText, 1);
    mcpSplit->addLayout(mcpRight, 2);

    mcpRoot->addLayout(mcpSplit, 1);
    tabs->addTab(mcpTab, "MCP && Python");

    // =========================================================================
    // TAB 3: System Prompt
    // =========================================================================
    auto* promptTab = new QWidget(this);
    auto* promptLayout = new QVBoxLayout(promptTab);
    promptLayout->addWidget(new QLabel("Host System Instructions:", promptTab));
    m_systemPrompt = new QTextEdit(promptTab);
    m_systemPrompt->setPlainText(m_settings.systemPrompt);
    promptLayout->addWidget(m_systemPrompt);
    tabs->addTab(promptTab, "System Prompt");

    // =========================================================================
    // Footer
    // =========================================================================
    auto* footer = new QHBoxLayout();
    m_footerStatusLabel = new QLabel("Ready.", this);
    m_footerStatusLabel->setObjectName("MutedNote");
    auto* saveBtn = new QPushButton("Save && Apply", this);
    saveBtn->setObjectName("PrimaryButton");
    saveBtn->setDefault(true);
    auto* closeBtn = new QPushButton("Close", this);
    footer->addWidget(m_footerStatusLabel, 1);
    footer->addWidget(saveBtn);
    footer->addWidget(closeBtn);
    root->addLayout(footer);

    const int activeProvIdx = m_defaultProviderCombo->findData(m_settings.activeProvider);
    if (activeProvIdx >= 0)
    {
        m_defaultProviderCombo->setCurrentIndex(activeProvIdx);
    }
    m_defaultModelCombo->setCurrentText(m_settings.activeModel);
    m_autoFastModelCombo->setCurrentText(m_settings.autoFastModel);
    m_autoReasoningModelCombo->setCurrentText(m_settings.autoReasoningModel);

    connect(m_defaultProviderCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &AgentSettingsDialog::onDefaultProviderChanged);
    connect(refreshModelsBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onRefreshModelsClicked);
    connect(refreshSpendBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onRefreshSpendClicked);
    connect(testActiveBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onTestActiveConnection);
    connect(testAllBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onTestAllConfigured);

    connect(googleSsoBtn, &QPushButton::clicked, this, [this]() {
        m_oauthBroker->startSignIn("gemini", m_settings);
    });
    connect(openRouterSsoBtn, &QPushButton::clicked, this, [this]() {
        m_oauthBroker->startSignIn("openrouter", m_settings);
    });
    connect(openAiSsoBtn, &QPushButton::clicked, this, [this]() {
        m_oauthBroker->startSignIn("openai", m_settings);
    });

    connect(linkOpenRouterBtn, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl("https://openrouter.ai/credits"));
    });
    connect(linkGoogleBtn, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl("https://aistudio.google.com/app/apikey"));
    });
    connect(linkOpenAiBtn, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl("https://platform.openai.com/settings/organization/billing/overview"));
    });
    connect(linkMetaBtn, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl("https://llama.developer.meta.com/"));
    });
    connect(linkOllamaBtn, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl("https://ollama.com/"));
    });
    connect(m_advancedToggleBtn, &QPushButton::toggled, this, [this](bool checked) {
        if (m_advancedCard)
        {
            m_advancedCard->setVisible(checked);
        }
    });

    connect(m_quickServiceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &AgentSettingsDialog::onQuickServiceChanged);
    connect(m_openKeysBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onOpenServiceKeysUrl);
    connect(m_openBillingBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onOpenServiceBillingUrl);
    connect(m_quickSsoBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onQuickBrowserSignIn);
    connect(testActivateBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onTestAndActivateKey);
    connect(clearKeyBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onClearSelectedKey);

    connect(m_setupPythonBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onSetupPythonEnv);
    connect(importJsonBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onImportMcpJson);
    connect(applyReloadBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onApplyMcpJsonAndReload);
    connect(refreshDiagBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onRefreshDiagnostics);

    connect(saveBtn, &QPushButton::clicked, this, &AgentSettingsDialog::onSaveClicked);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);

    onQuickServiceChanged(0);
    refreshStatusBanners();
    onRefreshDiagnostics();
    populateModelsForActiveProvider();
    onRefreshSpendClicked();
}

QString AgentSettingsDialog::currentQuickProviderId() const
{
    return m_quickServiceCombo->currentData().toString();
}

void AgentSettingsDialog::refreshStatusBanners()
{
    QStringList configuredNames;
    QStringList signedInAccounts;

    for (const auto& p : m_settings.providers)
    {
        const ProviderCredential cred = m_vault ? m_vault->effectiveCredential(p.id) : ProviderCredential();
        if (cred.hasAnySecret())
        {
            QString shortName = p.displayName.section('(', 0, 0).trimmed();
            if (shortName.isEmpty())
            {
                shortName = p.id;
            }
            configuredNames.append(shortName);

            const QString label = cred.accountLabel.isEmpty() ? cred.authType : cred.accountLabel;
            signedInAccounts.append(QString("%1 (%2)").arg(label, p.id));
        }
    }

    QString banner = configuredNames.isEmpty()
        ? QStringLiteral("Configured Providers: None yet - use 1-Click Browser Sign-In below")
        : QString("Configured Providers: %1").arg(configuredNames.join(", "));
    if (!m_openRouterCreditsText.isEmpty())
    {
        banner += QString("  |  %1").arg(m_openRouterCreditsText);
    }
    m_configuredSummaryBanner->setText(banner);

    m_signedInAccountsLabel->setText(
        signedInAccounts.isEmpty()
            ? QStringLiteral("Signed in as: Not signed in yet")
            : QString("Signed in as: %1").arg(signedInAccounts.join("  |  "))
    );

    const QString qId = currentQuickProviderId();
    if (m_vault && !qId.isEmpty())
    {
        const ProviderCredential qCred = m_vault->effectiveCredential(qId);
        m_quickVaultStatusLabel->setText(
            qCred.hasAnySecret()
                ? QString("Signed in: %1").arg(qCred.maskedSummary())
                : QStringLiteral("Status: Not configured yet")
        );
    }
}

void AgentSettingsDialog::populateModelsForActiveProvider()
{
    const QString provId = m_defaultProviderCombo->currentData().toString();
    const ProviderEndpointConfig* prov = m_settings.findProvider(provId);
    if (!prov)
    {
        return;
    }

    const QString savedDefault = LlmClient::selectedModelId(m_defaultModelCombo);
    const QString savedFast = LlmClient::selectedModelId(m_autoFastModelCombo);
    const QString savedReason = LlmClient::selectedModelId(m_autoReasoningModelCombo);

    const QStringList curated = LlmClient::curatedModelsForProvider(provId);
    QPointer<AgentSettingsDialog> self(this);
    auto applyModelList = [self, provCopy = *prov, savedDefault, savedFast, savedReason](const QList<ModelDescriptor>& list) {
        if (!self)
        {
            return;
        }
        auto containsId = [&list](const QString& id) {
            for (const ModelDescriptor& d : list)
            {
                if (d.id == id)
                {
                    return true;
                }
            }
            return false;
        };

        const QString defModel = containsId(savedDefault)
            ? savedDefault
            : (containsId(provCopy.defaultModel) ? provCopy.defaultModel : (list.isEmpty() ? savedDefault : list.first().id));
        const QString fastModel = containsId(savedFast) ? savedFast : defModel;
        const QString reasonModel = containsId(savedReason)
            ? savedReason
            : (containsId(provCopy.reasoningModel) ? provCopy.reasoningModel : defModel);

        LlmClient::populateAnnotatedModelCombo(self->m_defaultModelCombo, list, defModel);
        LlmClient::populateAnnotatedModelCombo(self->m_autoFastModelCombo, list, fastModel);
        LlmClient::populateAnnotatedModelCombo(self->m_autoReasoningModelCombo, list, reasonModel);
    };

    if (m_llmClient)
    {
        const ProviderCredential cred = m_vault ? m_vault->effectiveCredential(provId) : ProviderCredential();
        m_llmClient->fetchModelDescriptors(*prov, cred, [applyModelList, curated](const QList<ModelDescriptor>& liveModels, const QString&) {
            if (!liveModels.isEmpty())
            {
                applyModelList(liveModels);
            }
            else
            {
                QList<ModelDescriptor> fallback;
                for (const QString& c : curated)
                {
                    ModelDescriptor d;
                    d.id = c;
                    d.supportsVision = true;
                    d.costTier = QStringLiteral("$$");
                    fallback.append(d);
                }
                applyModelList(fallback);
            }
        });
    }
    else
    {
        QList<ModelDescriptor> fallback;
        for (const QString& c : curated)
        {
            ModelDescriptor d;
            d.id = c;
            d.supportsVision = true;
            d.costTier = QStringLiteral("$$");
            fallback.append(d);
        }
        applyModelList(fallback);
    }
}

void AgentSettingsDialog::onDefaultProviderChanged(int index)
{
    if (index < 0)
    {
        return;
    }
    const QString provId = m_defaultProviderCombo->currentData().toString();
    m_settings.activeProvider = provId;
    if (const ProviderEndpointConfig* p = m_settings.findProvider(provId))
    {
        m_defaultModelCombo->setCurrentText(p->defaultModel);
        m_autoFastModelCombo->setCurrentText(p->defaultModel);
        m_autoReasoningModelCombo->setCurrentText(p->reasoningModel.isEmpty() ? p->defaultModel : p->reasoningModel);
    }
    populateModelsForActiveProvider();
}

void AgentSettingsDialog::onRefreshModelsClicked()
{
    populateModelsForActiveProvider();
}

void AgentSettingsDialog::onRefreshSpendClicked()
{
    if (!m_llmClient || !m_vault)
    {
        return;
    }
    const ProviderCredential orCred = m_vault->effectiveCredential("openrouter");
    if (!orCred.hasAnySecret())
    {
        return;
    }
    QPointer<AgentSettingsDialog> self(this);
    m_llmClient->fetchOpenRouterCredits(orCred, [self](bool ok, const QString& summary) {
        if (self && ok)
        {
            self->m_openRouterCreditsText = summary;
            self->refreshStatusBanners();
        }
    });
}

void AgentSettingsDialog::onTestActiveConnection()
{
    if (!m_llmClient)
    {
        return;
    }
    const QString provId = m_defaultProviderCombo->currentData().toString();
    const ProviderEndpointConfig* prov = m_settings.findProvider(provId);
    if (!prov)
    {
        return;
    }
    const ProviderCredential cred = m_vault ? m_vault->effectiveCredential(provId) : ProviderCredential();
    const QString model = LlmClient::selectedModelId(m_defaultModelCombo);

    m_footerStatusLabel->setText(QString("Testing connection to %1 (%2)...").arg(prov->displayName, model));
    QPointer<AgentSettingsDialog> self(this);
    m_llmClient->testProviderConnection(*prov, cred, model, [self](bool ok, const QString& detail) {
        if (!self)
        {
            return;
        }
        self->m_footerStatusLabel->setText(detail);
        if (ok)
        {
            QMessageBox::information(self, "Connection Succeeded", detail);
        }
        else
        {
            QMessageBox::warning(self, "Connection Failed", detail);
        }
    });
}

void AgentSettingsDialog::onTestAllConfigured()
{
    if (!m_llmClient || !m_vault)
    {
        return;
    }
    int tested = 0;
    for (const auto& p : m_settings.providers)
    {
        const ProviderCredential cred = m_vault->effectiveCredential(p.id);
        if (!cred.hasAnySecret())
        {
            continue;
        }
        ++tested;
        m_llmClient->testProviderConnection(p, cred, p.defaultModel, [this](bool, const QString& detail) {
            m_footerStatusLabel->setText(detail);
        });
    }
    if (tested == 0)
    {
        QMessageBox::information(this, "Test All", "No providers have credentials configured yet.");
    }
}

void AgentSettingsDialog::onQuickServiceChanged(int)
{
    const QString id = currentQuickProviderId();
    if (id == "gemini")
    {
        m_quickStepsLabel->setText(
            "Step 1: Click 'Open Google AI Studio Keys', sign in, and click 'Create API Key'.\n"
            "Step 2: Or click 'Sign in with Google' above for 1-Click OAuth sign-in.\n"
            "Step 3: Paste the key below and click 'Test & Activate'."
        );
        m_openKeysBtn->setText("1. Open Google AI Studio Keys");
        m_openBillingBtn->setText("2. Open AI Studio Billing");
        m_quickSsoBtn->setVisible(true);
    }
    else if (id == "openrouter")
    {
        m_quickStepsLabel->setText(
            "Step 1: Use '1-Click Browser Sign-In' (OpenRouter SSO) or create a key on OpenRouter.ai.\n"
            "Step 2: Add credits on OpenRouter Credits page to access Gemini, Claude, and GPT-4.1.\n"
            "Step 3: Click 'Test & Activate'."
        );
        m_openKeysBtn->setText("1. Open OpenRouter Keys");
        m_openBillingBtn->setText("2. Open OpenRouter Credits");
        m_quickSsoBtn->setVisible(true);
    }
    else if (id == "openai")
    {
        m_quickStepsLabel->setText(
            "Step 1: Open OpenAI Platform API Keys or use 1-Click ChatGPT/OpenAI Sign-In.\n"
            "Step 2: Paste your API key below and click 'Test & Activate'."
        );
        m_openKeysBtn->setText("1. Open OpenAI API Keys");
        m_openBillingBtn->setText("2. Open OpenAI Billing");
        m_quickSsoBtn->setVisible(true);
    }
    else if (id == "anthropic")
    {
        m_quickStepsLabel->setText(
            "Step 1: Open Anthropic Console Keys and create an API key.\n"
            "Step 2: Paste your API key below and click 'Test & Activate'."
        );
        m_openKeysBtn->setText("1. Open Anthropic Console");
        m_openBillingBtn->setText("2. Open Anthropic Billing");
        m_quickSsoBtn->setVisible(false);
    }
    else
    {
        m_quickStepsLabel->setText("Paste an API key below (or leave blank for local Ollama) and click 'Test & Activate'.");
        m_openKeysBtn->setText("1. Open Provider Portal");
        m_openBillingBtn->setText("2. Open Docs");
        m_quickSsoBtn->setVisible(false);
    }
    m_quickApiKeyEdit->clear();
    refreshStatusBanners();
}

void AgentSettingsDialog::onOpenServiceKeysUrl()
{
    const QString id = currentQuickProviderId();
    QUrl url("https://aistudio.google.com/app/apikey");
    if (id == "openrouter")
    {
        url = QUrl("https://openrouter.ai/keys");
    }
    else if (id == "openai")
    {
        url = QUrl("https://platform.openai.com/api-keys");
    }
    else if (id == "anthropic")
    {
        url = QUrl("https://console.anthropic.com/settings/keys");
    }
    else if (id == "meta")
    {
        url = QUrl("https://llama.developer.meta.com/");
    }
    else if (id == "custom")
    {
        url = QUrl("https://ollama.com/");
    }
    QDesktopServices::openUrl(url);
}

void AgentSettingsDialog::onOpenServiceBillingUrl()
{
    const QString id = currentQuickProviderId();
    QUrl url("https://aistudio.google.com/app/plan_information");
    if (id == "openrouter")
    {
        url = QUrl("https://openrouter.ai/credits");
    }
    else if (id == "openai")
    {
        url = QUrl("https://platform.openai.com/settings/organization/billing/overview");
    }
    else if (id == "anthropic")
    {
        url = QUrl("https://console.anthropic.com/settings/billing");
    }
    else if (id == "custom")
    {
        url = QUrl("https://ollama.com/library");
    }
    QDesktopServices::openUrl(url);
}

void AgentSettingsDialog::onQuickBrowserSignIn()
{
    const QString id = currentQuickProviderId();
    m_oauthBroker->startSignIn(id, m_settings);
}

void AgentSettingsDialog::onTestAndActivateKey()
{
    const QString id = currentQuickProviderId();
    const QString key = m_quickApiKeyEdit->text().trimmed();
    if (!key.isEmpty() && m_vault)
    {
        m_vault->saveApiKey(id, key);
        m_quickApiKeyEdit->clear();
    }

    const int idx = m_defaultProviderCombo->findData(id);
    if (idx >= 0)
    {
        m_defaultProviderCombo->setCurrentIndex(idx);
    }
    refreshStatusBanners();
    onRefreshSpendClicked();
    onTestActiveConnection();
}

void AgentSettingsDialog::onClearSelectedKey()
{
    const QString id = currentQuickProviderId();
    if (m_vault && !id.isEmpty())
    {
        m_vault->clearCredential(id);
        refreshStatusBanners();
        m_footerStatusLabel->setText(QString("Cleared stored credential for '%1'.").arg(id));
    }
}

void AgentSettingsDialog::onSetupPythonEnv()
{
    if (!m_pythonEnv)
    {
        return;
    }
    m_setupPythonBtn->setEnabled(false);
    m_setupPythonBtn->setText("Setting up Python...");
    m_pythonStatusLabel->setText("Initializing %LOCALAPPDATA%/Sketch2Pose/python_env and packages (mcp, Pillow, numpy, trimesh, faster-whisper)...");

    QPointer<AgentSettingsDialog> self(this);
    m_pythonEnv->bootstrapEnvironmentAsync([self](bool ok, const QString& output) {
        if (!self)
        {
            return;
        }
        self->m_setupPythonBtn->setEnabled(true);
        self->m_setupPythonBtn->setText("Setup / Repair Python Env");
        self->m_pythonStatusLabel->setText(PythonEnvManager::statusSummary());
        self->onRefreshDiagnostics();
        if (ok)
        {
            QMessageBox::information(self, "Python Environment Ready", output.isEmpty() ? PythonEnvManager::statusSummary() : output);
        }
        else
        {
            QMessageBox::warning(self, "Python Setup Failed", output);
        }
    });
}

bool AgentSettingsDialog::commitMcpJsonFromEditor(bool showErrorDialog)
{
    if (!m_mcpJsonEditor)
    {
        return true;
    }
    const QByteArray raw = m_mcpJsonEditor->toPlainText().toUtf8();
    QJsonParseError parseErr{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject())
    {
        if (showErrorDialog)
        {
            QMessageBox::warning(
                this,
                "Invalid mcp.json",
                QString("JSON parse error at offset %1: %2").arg(parseErr.offset).arg(parseErr.errorString())
            );
        }
        return false;
    }
    QString err;
    if (!m_settings.applyMcpServersJson(doc.object(), &err))
    {
        if (showErrorDialog)
        {
            QMessageBox::warning(this, "Invalid mcp.json", err);
        }
        return false;
    }
    return true;
}

void AgentSettingsDialog::onImportMcpJson()
{
    const QString path = QFileDialog::getOpenFileName(
        this,
        "Import mcp.json",
        m_settings.lastAttachmentDir,
        "JSON Files (*.json)"
    );
    if (path.isEmpty())
    {
        return;
    }
    m_settings.lastAttachmentDir = QFileInfo(path).absolutePath();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
    {
        QMessageBox::warning(this, "Import Failed", "Could not open file: " + path);
        return;
    }
    m_mcpJsonEditor->setPlainText(QString::fromUtf8(f.readAll()));
    onApplyMcpJsonAndReload();
}

void AgentSettingsDialog::onApplyMcpJsonAndReload()
{
    if (!commitMcpJsonFromEditor(true))
    {
        return;
    }
    AgentSettingsStore::save(m_settings);
    if (m_mcpHub)
    {
        const QStringList errs = m_mcpHub->reloadServers(m_settings.mcpServers);
        onRefreshDiagnostics();
        if (!errs.isEmpty())
        {
            m_diagnosticsText->append("\nReload Errors:\n" + errs.join("\n"));
        }
    }
}

void AgentSettingsDialog::onRefreshDiagnostics()
{
    if (m_pythonStatusLabel)
    {
        m_pythonStatusLabel->setText(PythonEnvManager::statusSummary());
    }
    if (m_mcpToolsSummary && m_mcpHub)
    {
        m_mcpToolsSummary->setPlainText(m_mcpHub->toolSummaryReport());
    }
    if (!m_diagnosticsText)
    {
        return;
    }
    QStringList report;
    report.append("Sketch2Pose Bridge: http://127.0.0.1:18490");
    report.append("Settings File: " + AgentSettingsStore::settingsFilePath());
    report.append("mcp.json File: " + AgentSettingsStore::mcpJsonFilePath());
    report.append("Log File: " + QDir(AgentSettingsStore::settingsDirPath()).filePath("logs/host_runtime.log"));
    if (m_mcpHub)
    {
        report.append(m_mcpHub->diagnosticsReport());
    }
    m_diagnosticsText->setPlainText(report.join("\n"));
}

void AgentSettingsDialog::onSaveClicked()
{
    if (!commitMcpJsonFromEditor(true))
    {
        return;
    }
    m_settings.activeProvider = m_defaultProviderCombo->currentData().toString();
    m_settings.activeModel = LlmClient::selectedModelId(m_defaultModelCombo);
    m_settings.autoModelRouting = m_autoRoutingCheck->isChecked();
    m_settings.autoFastModel = LlmClient::selectedModelId(m_autoFastModelCombo);
    m_settings.autoReasoningModel = LlmClient::selectedModelId(m_autoReasoningModelCombo);
    m_settings.systemPrompt = m_systemPrompt->toPlainText();

    if (ProviderEndpointConfig* p = m_settings.findProviderMutable(m_settings.activeProvider))
    {
        if (!m_settings.activeModel.isEmpty())
        {
            p->defaultModel = m_settings.activeModel;
        }
    }
    accept();
}

AgentSettings AgentSettingsDialog::settings() const
{
    return m_settings;
}
