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

#include <atomic>
#include <functional>
#include <memory>
#include <QByteArray>
#include <QMap>
#include <QObject>
#include <QString>

struct WinHttpResponse
{
    bool transportOk = false;
    bool cancelled = false;
    bool sawSseData = false;
    int statusCode = 0;
    QByteArray body;
    QString errorText;

    bool isSuccess() const { return transportOk && !cancelled && statusCode >= 200 && statusCode < 300; }
};

/**
 * Pure Win32 WinHTTP async & SSE streaming client.
 * Avoids Qt6Network cross-DLL heap allocations against dzsdkmemory, preventing 0xc0000374 crashes.
 */
class WinHttpClient
{
public:
    static void requestAsync(
        QObject* context,
        const QString& method,
        const QString& url,
        const QMap<QString, QString>& headers,
        const QByteArray& body,
        std::function<void(const WinHttpResponse&)> callback,
        int timeoutMs = 120000
    );

    static void getAsync(
        QObject* context,
        const QString& url,
        const QMap<QString, QString>& headers,
        std::function<void(const WinHttpResponse&)> callback,
        int timeoutMs = 30000
    );

    static void postAsync(
        QObject* context,
        const QString& url,
        const QMap<QString, QString>& headers,
        const QByteArray& body,
        std::function<void(const WinHttpResponse&)> callback,
        int timeoutMs = 120000
    );

    /**
     * Streams Server-Sent Events (SSE `data: ...` lines) incrementally on the context QObject's thread
     * as packets arrive over WinHTTP, then invokes onFinished when the stream closes or cancels.
     */
    static void postStreamAsync(
        QObject* context,
        const QString& url,
        const QMap<QString, QString>& headers,
        const QByteArray& body,
        std::shared_ptr<std::atomic<bool>> cancelToken,
        std::function<void(const QByteArray& sseDataPayload)> onSseData,
        std::function<void(const WinHttpResponse&)> onFinished,
        int timeoutMs = 180000
    );
};
