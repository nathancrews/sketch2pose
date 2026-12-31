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

#include "pluginmain.h"

#include "dzapp.h"
#include "daz/daz_bridge_service.h"
#include "version.h"

DazAiHostPlugin::DazAiHostPlugin()
    : DzPlugin("S2P MCP AI Host & Sketch2Pose MCP")
{
}

void DazAiHostPlugin::startup()
{
    DzPlugin::startup();
    DazBridgeService::instance().ensureStarted(18490);
}

void DazAiHostPlugin::shutdown()
{
    DazBridgeService::instance().stop();
    DzPlugin::shutdown();
}

DZ_CUSTOM_PLUGIN_DEFINITION(DazAiHostPlugin);
DZ_PLUGIN_AUTHOR("Nathan Crews");
DZ_PLUGIN_VERSION(PLUGIN_MAJOR, PLUGIN_MINOR, PLUGIN_REV, PLUGIN_BUILD);
DZ_PLUGIN_DESCRIPTION(
    QString("Native Open AI Host & Localhost JSON-RPC Scene Bridge for %1. "
            "Provides a dockable AI Host pane with multi-provider sign-in, standard mcp.json "
            "MCP server hosting, Odyssey Python script execution, and an independent HTTP scene bridge "
            "for Sketch2Pose and third-party MCP servers.")
        .arg(DzApp::getDisplayName())
);
