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

#include <QDialog>
#include "host/agent_settings.h"

class CredentialVault;
class LlmClient;
class LoopbackOAuthBroker;
class McpHub;
class PythonEnvManager;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTextEdit;

/**
 * Settings dialog for S2P MCP AI Host:
 * - Tab 1: Accounts & Models (1-Click Browser Sign-In, Account Links, & Advanced Manual Keys)
 * - Tab 2: MCP & Python (Managed S2P AI Host Python environment + mcp.json editor + live tool summary)
 * - Tab 3: System Prompt
 */
class AgentSettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit AgentSettingsDialog(
        const AgentSettings& settings,
        CredentialVault* vault,
        LlmClient* llmClient,
        McpHub* mcpHub,
        PythonEnvManager* pythonEnv,
        QWidget* parent = nullptr
    );

    AgentSettings settings() const;

private slots:
    void onDefaultProviderChanged(int index);
    void onRefreshModelsClicked();
    void onRefreshSpendClicked();
    void onTestActiveConnection();
    void onTestAllConfigured();

    void onQuickServiceChanged(int index);
    void onOpenServiceKeysUrl();
    void onOpenServiceBillingUrl();
    void onQuickBrowserSignIn();
    void onTestAndActivateKey();
    void onClearSelectedKey();

    void onSetupPythonEnv();
    void onImportMcpJson();
    void onApplyMcpJsonAndReload();
    void onRefreshDiagnostics();
    void onSaveClicked();

private:
    QString currentQuickProviderId() const;
    void refreshStatusBanners();
    void populateModelsForActiveProvider();
    bool commitMcpJsonFromEditor(bool showErrorDialog);

    AgentSettings m_settings;
    CredentialVault* m_vault = nullptr;
    LlmClient* m_llmClient = nullptr;
    McpHub* m_mcpHub = nullptr;
    PythonEnvManager* m_pythonEnv = nullptr;
    LoopbackOAuthBroker* m_oauthBroker = nullptr;
    QString m_openRouterCreditsText;

    // Tab 1: Accounts & Models
    QLabel* m_configuredSummaryBanner = nullptr;
    QComboBox* m_defaultProviderCombo = nullptr;
    QComboBox* m_defaultModelCombo = nullptr;
    QCheckBox* m_autoRoutingCheck = nullptr;
    QComboBox* m_autoFastModelCombo = nullptr;
    QComboBox* m_autoReasoningModelCombo = nullptr;
    QLabel* m_signedInAccountsLabel = nullptr;

    QComboBox* m_quickServiceCombo = nullptr;
    QLabel* m_quickStepsLabel = nullptr;
    QPushButton* m_openKeysBtn = nullptr;
    QPushButton* m_openBillingBtn = nullptr;
    QPushButton* m_quickSsoBtn = nullptr;
    QLabel* m_quickVaultStatusLabel = nullptr;
    QLineEdit* m_quickApiKeyEdit = nullptr;
    QPushButton* m_advancedToggleBtn = nullptr;
    QWidget* m_advancedCard = nullptr;

    // Tab 2: MCP & Python
    QLabel* m_pythonStatusLabel = nullptr;
    QPushButton* m_setupPythonBtn = nullptr;
    QPlainTextEdit* m_mcpJsonEditor = nullptr;
    QTextEdit* m_mcpToolsSummary = nullptr;
    QTextEdit* m_diagnosticsText = nullptr;

    // Tab 3: System Prompt
    QTextEdit* m_systemPrompt = nullptr;

    // Footer
    QLabel* m_footerStatusLabel = nullptr;
};
