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

#include <QString>

/**
 * Centralized dark theme stylesheets for the S2P MCP AI Host.
 */
class HostTheme
{
public:
    static QString paneStyleSheet()
    {
        return QStringLiteral(R"(
            QWidget#Sketch2PoseAIHost {
                background-color: #0f141b;
                color: #e6edf3;
                font-family: 'Segoe UI', sans-serif;
                font-size: 12px;
            }
            QFrame#HeaderBar {
                background-color: #141a23;
                border-bottom: 1px solid #263040;
            }
            QFrame#MultiChatBar {
                background-color: #121821;
                border-bottom: 1px solid #1f2836;
            }
            QFrame#ComposerBar {
                background-color: #141a23;
                border-top: 1px solid #263040;
            }
            QFrame#DiagDrawer {
                background-color: #0c1017;
                border-top: 1px solid #263040;
            }
            QFrame#ActivityBanner {
                background-color: #121821;
                border: 1px solid #1f2836;
                border-radius: 4px;
            }
            QFrame#UserBubble {
                background-color: #172a46;
                border: 1px solid #2f5d9f;
                border-radius: 6px;
            }
            QFrame#AssistantBubble {
                background-color: #171e28;
                border: 1px solid #263040;
                border-radius: 6px;
            }
            QFrame#ThinkingCard {
                background-color: #131924;
                border: 1px solid #2c3a52;
                border-radius: 6px;
            }
            QFrame#ToolCard {
                background-color: #131922;
                border: 1px solid #232e3f;
                border-radius: 6px;
            }
            QComboBox {
                background-color: #0c1017;
                color: #e6edf3;
                border: 1px solid #263040;
                border-radius: 4px;
                padding: 3px 7px;
                font-size: 11.5px;
            }
            QComboBox QAbstractItemView {
                background-color: #141a23;
                color: #e6edf3;
                selection-background-color: #2563eb;
                selection-color: #ffffff;
            }
            QMenu {
                background-color: #131922;
                color: #e6edf3;
                border: 1px solid #2b3a4d;
                padding: 4px;
            }
            QMenu::item {
                background-color: transparent;
                color: #e6edf3;
                padding: 5px 14px;
                border-radius: 3px;
            }
            QMenu::item:selected {
                background-color: #2563eb;
                color: #ffffff;
            }
            QPlainTextEdit#ComposerInput {
                background-color: #0c1017;
                color: #e6edf3;
                border: 1px solid #263040;
                border-radius: 5px;
                padding: 5px 7px;
                font-size: 12px;
                selection-background-color: #2563eb;
                selection-color: #ffffff;
            }
            QPlainTextEdit#ComposerInput:focus {
                border: 1px solid #3b82f6;
            }
            QPlainTextEdit#MonospaceDetail {
                background-color: #0c1017;
                color: #9fb0c3;
                border: 1px solid #1f2836;
                border-radius: 4px;
                padding: 5px;
                font-family: 'Consolas', monospace;
                font-size: 11px;
            }
            QPushButton#SmallHeaderBtn {
                background-color: #1c2430;
                color: #9fb0c3;
                border: 1px solid #2d3848;
                border-radius: 4px;
                padding: 2px 8px;
                font-size: 11px;
            }
            QPushButton#SmallHeaderBtn:hover {
                background-color: #263142;
                color: #e6edf3;
            }
            QPushButton#ExpanderHeaderBtn {
                background-color: transparent;
                color: #9fb0c3;
                border: none;
                text-align: left;
                padding: 3px 4px;
                font-size: 11.5px;
                font-weight: 600;
            }
            QPushButton#ExpanderHeaderBtn:hover {
                color: #e6edf3;
            }
            QPushButton#DictateBtn {
                background-color: #1c2430;
                color: #e6edf3;
                border: 1px solid #2d3848;
                border-radius: 4px;
                padding: 5px 12px;
                font-size: 11.5px;
                font-weight: 600;
            }
            QPushButton#DictateBtn:hover {
                background-color: #263142;
            }
            QPushButton#SendBtn {
                background-color: #2563eb;
                color: #ffffff;
                border: 1px solid #3b82f6;
                border-radius: 4px;
                padding: 5px 15px;
                font-size: 11.5px;
                font-weight: 600;
            }
            QPushButton#SendBtn:hover {
                background-color: #1d4ed8;
            }
            QProgressBar#ActivityProgress {
                background-color: #0c1017;
                border: none;
                border-radius: 2px;
            }
            QProgressBar#ActivityProgress::chunk {
                background-color: #3b82f6;
                border-radius: 2px;
            }
            QScrollArea {
                background-color: #0f141b;
                border: none;
            }
        )");
    }

    static QString dialogStyleSheet()
    {
        return QStringLiteral(R"(
            QDialog {
                background-color: #0d1117;
                color: #e6edf3;
                font-family: 'Segoe UI', sans-serif;
                font-size: 12px;
            }
            QTabWidget::pane {
                border: 1px solid #262c36;
                background-color: #0d1117;
                border-radius: 6px;
            }
            QTabBar::tab {
                background-color: #161b22;
                color: #9ca3af;
                border: 1px solid #262c36;
                padding: 7px 16px;
                margin-right: 4px;
                border-top-left-radius: 6px;
                border-top-right-radius: 6px;
                font-weight: 600;
            }
            QTabBar::tab:selected {
                background-color: #1f2733;
                color: #ffffff;
                border-bottom-color: #2f81f7;
            }
            QFrame#SettingsCard {
                background-color: #161b22;
                border: 1px solid #28303d;
                border-radius: 8px;
            }
            QLabel#CardTitle {
                color: #f0f6fc;
                font-size: 13px;
                font-weight: 700;
            }
            QLabel#GreenBanner {
                background-color: #12261e;
                color: #3fb950;
                border: 1px solid #1f472f;
                border-radius: 6px;
                padding: 7px 10px;
                font-weight: 600;
            }
            QLabel#GreenInline {
                color: #3fb950;
                font-weight: 600;
            }
            QLabel#MutedNote {
                color: #9ca3af;
                font-size: 11px;
            }
            QLineEdit, QComboBox, QTextEdit, QPlainTextEdit {
                background-color: #0d1117;
                color: #e6edf3;
                border: 1px solid #30363d;
                border-radius: 5px;
                padding: 5px 8px;
            }
            QComboBox QAbstractItemView {
                background-color: #161b22;
                color: #e6edf3;
                selection-background-color: #2563eb;
            }
            QPushButton {
                background-color: #21262d;
                color: #e6edf3;
                border: 1px solid #363e48;
                border-radius: 5px;
                padding: 6px 13px;
                font-weight: 600;
            }
            QPushButton:hover {
                background-color: #2b323c;
            }
            QPushButton#PrimaryButton {
                background-color: #2563eb;
                color: #ffffff;
                border: 1px solid #3b82f6;
            }
            QPushButton#PrimaryButton:hover {
                background-color: #1d4ed8;
            }
        )");
    }
};
