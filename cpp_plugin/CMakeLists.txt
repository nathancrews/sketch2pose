# Copyright 2026 Nathan Crews
# Original Author: Nathan Crews
# SPDX-License-Identifier: Apache-2.0
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

cmake_minimum_required(VERSION 3.22.0)

project(daz_ai_host_plugin LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(DAZ_SDK_DIR "C:/Users/Public/Documents/My DAZ 3D Library/Daz Studio 6.26+ BETA SDK" CACHE PATH "Path to Daz Studio 6 SDK")
set(DAZ_STUDIO_EXE_DIR "C:/Program Files/DAZ 3D/DAZStudio6" CACHE PATH "Path to Daz Studio 6 executable directory")
set(Qt6_DIR "D:/Qt6.8/6.9.0/msvc2022_64/lib/cmake/Qt6" CACHE PATH "Path to Qt6Config.cmake")

list(APPEND CMAKE_PREFIX_PATH "${Qt6_DIR}")

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

if(WIN32)
    add_definitions(-D_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR -DDZ_QT_MIGRATION)
    add_compile_options("/MD" "/U_DEBUG" "/Zc:__cplusplus" "/permissive-")
endif()

set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN 1)

add_library(dzcore SHARED IMPORTED)
set_property(TARGET dzcore PROPERTY IMPORTED_IMPLIB "${DAZ_SDK_DIR}/x64/lib/dzcore.lib")
set_property(TARGET dzcore PROPERTY INTERFACE_INCLUDE_DIRECTORIES "${DAZ_SDK_DIR}/include")

add_library(dzsdkmemory SHARED IMPORTED)
set_property(TARGET dzsdkmemory PROPERTY IMPORTED_IMPLIB "${DAZ_SDK_DIR}/x64/lib/dzsdkmemory.lib")
set_property(TARGET dzsdkmemory PROPERTY INTERFACE_INCLUDE_DIRECTORIES "${DAZ_SDK_DIR}/include")

add_library(sketch2pose_plugin SHARED
    src/pluginmain.h
    src/pluginmain.cpp
    src/version.h
    src/sketch2pose.def
    src/daz/daz_bridge_service.h
    src/daz/daz_bridge_service.cpp
    src/daz/daz_scene_bridge.h
    src/daz/daz_scene_bridge.cpp
    src/daz/landmark_atlas.h
    src/daz/landmark_atlas.cpp
    src/daz/daz_http_server.h
    src/daz/daz_http_server.cpp
    src/host/agent_settings.h
    src/host/agent_settings.cpp
    src/host/credential_vault.h
    src/host/credential_vault.cpp
    src/host/host_prompt_builder.h
    src/host/host_prompt_builder.cpp
    src/host/python_env_manager.h
    src/host/python_env_manager.cpp
    src/host/winhttp_client.h
    src/host/winhttp_client.cpp
    src/host/voice_dictation.h
    src/host/voice_dictation.cpp
    src/host/oauth_broker.h
    src/host/oauth_broker.cpp
    src/host/mcp_stdio_client.h
    src/host/mcp_stdio_client.cpp
    src/host/mcp_hub.h
    src/host/mcp_hub.cpp
    src/host/llm_client.h
    src/host/llm_client.cpp
    src/ui/host_theme.h
    src/ui/markdown_formatter.h
    src/ui/markdown_formatter.cpp
    src/ui/chat_widgets.h
    src/ui/chat_widgets.cpp
    src/ui/keypoint_editor_dialog.h
    src/ui/keypoint_editor_dialog.cpp
    src/ui/ai_host_pane.h
    src/ui/ai_host_pane.cpp
    src/ui/settings_dialog.h
    src/ui/settings_dialog.cpp
    "${DAZ_SDK_DIR}/include/dzsdkmemorydefines.cpp"
)

set(S2P_BUILD_NUMBER 1)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../build.txt")
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../build.txt" _S2P_BUILD_LINES LIMIT_COUNT 1)
    if(_S2P_BUILD_LINES)
        list(GET _S2P_BUILD_LINES 0 _S2P_RAW_BUILD)
        string(STRIP "${_S2P_RAW_BUILD}" _S2P_RAW_BUILD)
        if(_S2P_RAW_BUILD MATCHES "^[0-9]+$")
            set(S2P_BUILD_NUMBER "${_S2P_RAW_BUILD}")
        endif()
    endif()
endif()
message(STATUS "Sketch2Pose version: 1.0.${S2P_BUILD_NUMBER}")

target_compile_definitions(sketch2pose_plugin PRIVATE
    PLUGIN_BUILD=${S2P_BUILD_NUMBER}
    PLUGIN_VERSION_STRING="1.0.${S2P_BUILD_NUMBER}"
)

target_include_directories(sketch2pose_plugin PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${DAZ_SDK_DIR}/include"
)

target_link_libraries(sketch2pose_plugin PRIVATE
    dzcore
    dzsdkmemory
    Crypt32
    Winhttp
    Winmm
    Ws2_32
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)

set_target_properties(sketch2pose_plugin PROPERTIES
    OUTPUT_NAME "dsp_sketch2pose"
)
