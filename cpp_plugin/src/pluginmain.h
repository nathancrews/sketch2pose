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

#include "dzversion.h"
#include "dzplugin.h"

/**
 * DAZ Studio 6 Plugin lifecycle class: starts the localhost DAZ Scene Bridge
 * during application startup and shuts it down cleanly on exit.
 */
class DazAiHostPlugin : public DzPlugin
{
    Q_OBJECT
public:
    DazAiHostPlugin();

protected:
    void startup() override;
    void shutdown() override;
};
