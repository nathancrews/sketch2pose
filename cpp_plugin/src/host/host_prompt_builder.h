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
#include <QStringList>

#include "host/agent_settings.h"

class McpHub;

struct PreparedUserTurn
{
    QString providerUserText;
    QStringList providerAttachmentPaths;
};

/**
 * Builds the provider-side system prompt and user-turn enrichment (DazPromptPreparer):
 *   1. Live capability roster of ALL configured mcp.json servers + host Python runner
 *   2. 2D-to-3D DAZ Translation Dictionary guidance when Sketch2Pose is active
 *   3. Auto-prepared live DAZ scene context + labeled (u,v) gridded sketch copy for Turn 1
 * without mutating the user's saved system prompt or visible chat transcript.
 */
class HostPromptBuilder
{
public:
    static QString buildEffectiveSystemPrompt(
        const AgentSettings& settings,
        const McpHub* mcpHub,
        const QString& userText,
        bool hasImageAttachments
    );

    static PreparedUserTurn prepareUserTurnForProvider(
        const QString& rawUserText,
        const QStringList& attachmentPaths,
        const McpHub* mcpHub
    );
};
