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

#include "daz/daz_http_server.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cctype>
#include <string>

#include "daz/daz_scene_bridge.h"

namespace {

int parseContentLength(const std::string& headers)
{
    std::string lower = headers;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const size_t pos = lower.find("content-length:");
    if (pos == std::string::npos)
    {
        return 0;
    }
    const size_t start = pos + 15;
    const size_t end = lower.find('\n', start);
    const std::string val = lower.substr(start, end == std::string::npos ? std::string::npos : end - start);
    try
    {
        return std::max(0, std::stoi(val));
    }
    catch (...)
    {
        return 0;
    }
}

} // namespace

DazHttpServer::DazHttpServer(DazSceneBridge* bridge, QObject* parent)
    : QObject(parent)
    , m_bridge(bridge)
{
    WSADATA wsaData{};
    WSAStartup(MAKEWORD(2, 2), &wsaData);
}

DazHttpServer::~DazHttpServer()
{
    stop();
}

bool DazHttpServer::start(quint16 port)
{
    stop();

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET)
    {
        return false;
    }

    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR)
    {
        closesocket(s);
        return false;
    }
    if (listen(s, SOMAXCONN) == SOCKET_ERROR)
    {
        closesocket(s);
        return false;
    }

    sockaddr_in boundAddr{};
    int addrLen = sizeof(boundAddr);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&boundAddr), &addrLen) == 0)
    {
        m_port = ntohs(boundAddr.sin_port);
    }
    else
    {
        m_port = port;
    }

    m_listenSock = static_cast<uintptr_t>(s);
    m_running = true;
    m_acceptThread = std::thread(&DazHttpServer::acceptLoop, this);
    return true;
}

void DazHttpServer::stop()
{
    m_running = false;
    const uintptr_t sockVal = m_listenSock;
    m_listenSock = static_cast<uintptr_t>(INVALID_SOCKET);
    if (sockVal != static_cast<uintptr_t>(INVALID_SOCKET))
    {
        closesocket(static_cast<SOCKET>(sockVal));
    }
    if (m_acceptThread.joinable())
    {
        m_acceptThread.join();
    }
}

void DazHttpServer::acceptLoop()
{
    while (m_running)
    {
        const SOCKET listenSock = static_cast<SOCKET>(m_listenSock);
        if (listenSock == INVALID_SOCKET)
        {
            break;
        }

        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listenSock, &readSet);
        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 150000; // 150 ms poll so shutdown never blocks indefinitely on accept()

        const int ready = select(0, &readSet, nullptr, nullptr, &tv);
        if (!m_running)
        {
            break;
        }
        if (ready <= 0)
        {
            continue;
        }

        SOCKET client = accept(listenSock, nullptr, nullptr);
        if (client == INVALID_SOCKET)
        {
            if (!m_running)
            {
                break;
            }
            continue;
        }
        handleClient(static_cast<uintptr_t>(client));
    }
}

void DazHttpServer::handleClient(uintptr_t clientSock)
{
    SOCKET s = static_cast<SOCKET>(clientSock);
    DWORD timeoutMs = 5000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

    std::string raw;
    char buf[4096];
    size_t headerEnd = std::string::npos;
    int contentLen = 0;

    while (true)
    {
        const int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0)
        {
            break;
        }
        raw.append(buf, static_cast<size_t>(n));
        if (headerEnd == std::string::npos)
        {
            headerEnd = raw.find("\r\n\r\n");
            if (headerEnd != std::string::npos)
            {
                contentLen = parseContentLength(raw.substr(0, headerEnd));
            }
        }
        if (headerEnd != std::string::npos && raw.size() >= headerEnd + 4 + static_cast<size_t>(contentLen))
        {
            break;
        }
    }

    QJsonObject respObj;
    if (headerEnd == std::string::npos)
    {
        respObj = QJsonObject{{"ok", false}, {"error", "Malformed HTTP request"}};
    }
    else
    {
        const std::string headerBlock = raw.substr(0, headerEnd);
        const std::string bodyStr = raw.substr(headerEnd + 4, static_cast<size_t>(contentLen));
        const size_t lineEnd = headerBlock.find("\r\n");
        const std::string firstLine = headerBlock.substr(0, lineEnd);

        if (firstLine.rfind("GET /health", 0) == 0)
        {
            respObj = m_bridge->executeCommand("get_status", QJsonObject());
        }
        else if (firstLine.rfind("POST /rpc", 0) == 0)
        {
            const QByteArray bodyBytes(bodyStr.data(), static_cast<qsizetype>(bodyStr.size()));
            const QJsonDocument doc = QJsonDocument::fromJson(bodyBytes);
            if (!doc.isObject())
            {
                respObj = QJsonObject{{"ok", false}, {"error", "Invalid JSON body"}};
            }
            else
            {
                const QJsonObject req = doc.object();
                const QString action = req.value("action").toString();
                const QJsonObject params = req.value("params").toObject();
                respObj = m_bridge->executeCommand(action, params);
            }
        }
        else
        {
            respObj = QJsonObject{{"ok", false}, {"error", "Unsupported route. Use GET /health or POST /rpc"}};
        }
    }

    const QByteArray jsonBytes = QJsonDocument(respObj).toJson(QJsonDocument::Compact);
    const std::string jsonStr(jsonBytes.constData(), static_cast<size_t>(jsonBytes.size()));
    const std::string httpResp =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/json\r\n"
        "Connection: close\r\n"
        "Content-Length: " + std::to_string(jsonStr.size()) + "\r\n\r\n" + jsonStr;

    size_t sentTotal = 0;
    while (sentTotal < httpResp.size())
    {
        const int sent = send(s, httpResp.data() + sentTotal, static_cast<int>(httpResp.size() - sentTotal), 0);
        if (sent <= 0)
        {
            break;
        }
        sentTotal += static_cast<size_t>(sent);
    }

    shutdown(s, SD_BOTH);
    closesocket(s);
}
