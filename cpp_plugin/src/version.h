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

#ifndef PLUGIN_MAJOR
#define PLUGIN_MAJOR 1
#endif
#ifndef PLUGIN_MINOR
#define PLUGIN_MINOR 0
#endif
#ifndef PLUGIN_REV
#define PLUGIN_REV   0
#endif
#ifndef PLUGIN_BUILD
#define PLUGIN_BUILD 1
#endif

#ifndef PLUGIN_VERSION_STRING
#define S2P_STR_HELPER(x) #x
#define S2P_STR(x) S2P_STR_HELPER(x)
#define PLUGIN_VERSION_STRING \
    S2P_STR(PLUGIN_MAJOR) "." S2P_STR(PLUGIN_MINOR) "." S2P_STR(PLUGIN_BUILD)
#endif
