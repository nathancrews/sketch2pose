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

#include <QObject>
#include <atomic>
#include <thread>

class DazSceneBridge;

/**
 * Pure Win32 Winsock2 localhost HTTP JSON-RPC server (127.0.0.1:18490).
 * Eliminates Qt6Network/QTcpSocket cross-DLL heap allocations against dzsdkmemory.
 */
class DazHttpServer : public QObject
{
    Q_OBJECT
public:
    explicit DazHttpServer(DazSceneBridge* bridge, QObject* parent = nullptr);
    ~DazHttpServer() override;

    bool start(quint16 port = 18490);
    void stop();
    quint16 port() const { return m_port; }

private:
    void acceptLoop();
    void handleClient(uintptr_t clientSock);

    DazSceneBridge* m_bridge = nullptr;
    uintptr_t m_listenSock = static_cast<uintptr_t>(~0ULL);
    quint16 m_port = 0;
    std::atomic<bool> m_running{false};
    std::thread m_acceptThread;
};
