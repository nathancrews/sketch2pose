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

#include "host/winhttp_client.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <QMetaObject>
#include <QPointer>
#include <QUrl>

#include <string>
#include <thread>
#include <vector>

namespace {

bool openAndSendWinHttp(
    const QString& method,
    const QString& urlStr,
    const QMap<QString, QString>& headers,
    const QByteArray& body,
    int timeoutMs,
    HINTERNET& outSession,
    HINTERNET& outConnect,
    HINTERNET& outRequest,
    int& outStatusCode,
    QString& outError)
{
    outSession = nullptr;
    outConnect = nullptr;
    outRequest = nullptr;
    outStatusCode = 0;

    const QUrl url(urlStr);
    if (!url.isValid() || url.host().isEmpty())
    {
        outError = QString("Invalid URL: %1").arg(urlStr);
        return false;
    }

    const bool isHttps = (url.scheme().compare("https", Qt::CaseInsensitive) == 0);
    const INTERNET_PORT port = static_cast<INTERNET_PORT>(
        url.port(isHttps ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT)
    );

    QString pathAndQuery = url.path(QUrl::FullyEncoded);
    if (pathAndQuery.isEmpty())
    {
        pathAndQuery = "/";
    }
    if (url.hasQuery())
    {
        pathAndQuery += "?" + url.query(QUrl::FullyEncoded);
    }

    outSession = WinHttpOpen(
        L"Sketch2Pose-DAZ/1.1",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!outSession)
    {
        outError = QString("WinHttpOpen failed (%1)").arg(GetLastError());
        return false;
    }

    WinHttpSetTimeouts(outSession, 15000, 15000, timeoutMs, timeoutMs);

    const std::wstring wHost = url.host().toStdWString();
    outConnect = WinHttpConnect(outSession, wHost.c_str(), port, 0);
    if (!outConnect)
    {
        outError = QString("WinHttpConnect failed (%1)").arg(GetLastError());
        WinHttpCloseHandle(outSession);
        outSession = nullptr;
        return false;
    }

    const std::wstring wMethod = method.toUpper().toStdWString();
    const std::wstring wPath = pathAndQuery.toStdWString();
    outRequest = WinHttpOpenRequest(
        outConnect,
        wMethod.c_str(),
        wPath.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        isHttps ? WINHTTP_FLAG_SECURE : 0
    );
    if (!outRequest)
    {
        outError = QString("WinHttpOpenRequest failed (%1)").arg(GetLastError());
        WinHttpCloseHandle(outConnect);
        WinHttpCloseHandle(outSession);
        outConnect = nullptr;
        outSession = nullptr;
        return false;
    }

    std::wstring headerBlock;
    for (auto it = headers.begin(); it != headers.end(); ++it)
    {
        headerBlock += it.key().toStdWString() + L": " + it.value().toStdWString() + L"\r\n";
    }
    if (!headerBlock.empty())
    {
        WinHttpAddRequestHeaders(
            outRequest,
            headerBlock.c_str(),
            static_cast<DWORD>(headerBlock.size()),
            WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE
        );
    }

    LPVOID bodyPtr = body.isEmpty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.constData());
    const DWORD bodyLen = static_cast<DWORD>(body.size());

    if (!WinHttpSendRequest(outRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, bodyPtr, bodyLen, bodyLen, 0))
    {
        outError = QString("WinHttpSendRequest failed (%1)").arg(GetLastError());
        WinHttpCloseHandle(outRequest);
        WinHttpCloseHandle(outConnect);
        WinHttpCloseHandle(outSession);
        outRequest = nullptr;
        outConnect = nullptr;
        outSession = nullptr;
        return false;
    }

    if (!WinHttpReceiveResponse(outRequest, nullptr))
    {
        outError = QString("WinHttpReceiveResponse failed (%1)").arg(GetLastError());
        WinHttpCloseHandle(outRequest);
        WinHttpCloseHandle(outConnect);
        WinHttpCloseHandle(outSession);
        outRequest = nullptr;
        outConnect = nullptr;
        outSession = nullptr;
        return false;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    WinHttpQueryHeaders(
        outRequest,
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &status,
        &statusSize,
        WINHTTP_NO_HEADER_INDEX
    );
    outStatusCode = static_cast<int>(status);
    return true;
}

WinHttpResponse executeWinHttpSync(
    const QString& method,
    const QString& urlStr,
    const QMap<QString, QString>& headers,
    const QByteArray& body,
    int timeoutMs)
{
    WinHttpResponse result;
    HINTERNET hSession = nullptr;
    HINTERNET hConnect = nullptr;
    HINTERNET hRequest = nullptr;

    if (!openAndSendWinHttp(method, urlStr, headers, body, timeoutMs, hSession, hConnect, hRequest, result.statusCode, result.errorText))
    {
        return result;
    }

    result.transportOk = true;

    std::string accum;
    char buf[8192];
    DWORD bytesRead = 0;
    while (WinHttpReadData(hRequest, buf, sizeof(buf), &bytesRead) && bytesRead > 0)
    {
        accum.append(buf, bytesRead);
        bytesRead = 0;
    }

    result.body = QByteArray(accum.data(), static_cast<qsizetype>(accum.size()));
    if (result.statusCode < 200 || result.statusCode >= 300)
    {
        result.errorText = QString("HTTP %1").arg(result.statusCode);
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return result;
}

} // namespace

void WinHttpClient::requestAsync(
    QObject* context,
    const QString& method,
    const QString& url,
    const QMap<QString, QString>& headers,
    const QByteArray& body,
    std::function<void(const WinHttpResponse&)> callback,
    int timeoutMs)
{
    QPointer<QObject> guard(context);
    std::thread([guard, method, url, headers, body, callback, timeoutMs]() {
        WinHttpResponse resp = executeWinHttpSync(method, url, headers, body, timeoutMs);
        if (!guard)
        {
            return;
        }
        QMetaObject::invokeMethod(
            guard.data(),
            [guard, callback, resp]() {
                if (guard && callback)
                {
                    callback(resp);
                }
            },
            Qt::QueuedConnection
        );
    }).detach();
}

void WinHttpClient::getAsync(
    QObject* context,
    const QString& url,
    const QMap<QString, QString>& headers,
    std::function<void(const WinHttpResponse&)> callback,
    int timeoutMs)
{
    requestAsync(context, QStringLiteral("GET"), url, headers, QByteArray(), callback, timeoutMs);
}

void WinHttpClient::postAsync(
    QObject* context,
    const QString& url,
    const QMap<QString, QString>& headers,
    const QByteArray& body,
    std::function<void(const WinHttpResponse&)> callback,
    int timeoutMs)
{
    requestAsync(context, QStringLiteral("POST"), url, headers, body, callback, timeoutMs);
}

void WinHttpClient::postStreamAsync(
    QObject* context,
    const QString& url,
    const QMap<QString, QString>& headers,
    const QByteArray& body,
    std::shared_ptr<std::atomic<bool>> cancelToken,
    std::function<void(const QByteArray& sseDataPayload)> onSseData,
    std::function<void(const WinHttpResponse&)> onFinished,
    int timeoutMs)
{
    QPointer<QObject> guard(context);
    std::thread([guard, url, headers, body, cancelToken, onSseData, onFinished, timeoutMs]() {
        WinHttpResponse result;
        if (cancelToken && cancelToken->load())
        {
            result.cancelled = true;
            return;
        }

        HINTERNET hSession = nullptr;
        HINTERNET hConnect = nullptr;
        HINTERNET hRequest = nullptr;

        QMap<QString, QString> reqHeaders = headers;
        if (!reqHeaders.contains("Accept"))
        {
            reqHeaders.insert("Accept", "text/event-stream");
        }

        if (!openAndSendWinHttp(QStringLiteral("POST"), url, reqHeaders, body, timeoutMs, hSession, hConnect, hRequest, result.statusCode, result.errorText))
        {
            if (guard && !(cancelToken && cancelToken->load()))
            {
                QMetaObject::invokeMethod(
                    guard.data(),
                    [guard, onFinished, result]() {
                        if (guard && onFinished)
                        {
                            onFinished(result);
                        }
                    },
                    Qt::QueuedConnection
                );
            }
            return;
        }

        result.transportOk = true;
        std::string rawAccum;
        std::string lineBuffer;
        bool sawSse = false;

        auto processLine = [&](std::string line) {
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            if (line.compare(0, 5, "data:") == 0)
            {
                std::size_t start = 5;
                while (start < line.size() && line[start] == ' ')
                {
                    ++start;
                }
                const std::string payloadStr = line.substr(start);
                if (!payloadStr.empty() && payloadStr != "[DONE]")
                {
                    sawSse = true;
                    const QByteArray chunkBytes(payloadStr.data(), static_cast<qsizetype>(payloadStr.size()));
                    if (guard && onSseData && !(cancelToken && cancelToken->load()))
                    {
                        QMetaObject::invokeMethod(
                            guard.data(),
                            [guard, cancelToken, onSseData, chunkBytes]() {
                                if (guard && onSseData && !(cancelToken && cancelToken->load()))
                                {
                                    onSseData(chunkBytes);
                                }
                            },
                            Qt::QueuedConnection
                        );
                    }
                }
            }
        };

        char buf[4096];
        DWORD bytesRead = 0;
        while (WinHttpReadData(hRequest, buf, sizeof(buf), &bytesRead) && bytesRead > 0)
        {
            if (cancelToken && cancelToken->load())
            {
                result.cancelled = true;
                break;
            }

            if (rawAccum.size() < 2 * 1024 * 1024)
            {
                rawAccum.append(buf, bytesRead);
            }

            if (result.statusCode >= 200 && result.statusCode < 300)
            {
                lineBuffer.append(buf, bytesRead);
                std::size_t nlPos = 0;
                while ((nlPos = lineBuffer.find('\n')) != std::string::npos)
                {
                    std::string oneLine = lineBuffer.substr(0, nlPos);
                    lineBuffer.erase(0, nlPos + 1);
                    processLine(std::move(oneLine));
                }
            }
            bytesRead = 0;
        }

        if (!result.cancelled && result.statusCode >= 200 && result.statusCode < 300 && !lineBuffer.empty())
        {
            processLine(std::move(lineBuffer));
        }

        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);

        if (cancelToken && cancelToken->load())
        {
            result.cancelled = true;
            return;
        }

        result.sawSseData = sawSse;
        result.body = QByteArray(rawAccum.data(), static_cast<qsizetype>(rawAccum.size()));
        if (result.statusCode < 200 || result.statusCode >= 300)
        {
            result.errorText = QString("HTTP %1").arg(result.statusCode);
        }

        if (guard)
        {
            QMetaObject::invokeMethod(
                guard.data(),
                [guard, cancelToken, onFinished, result]() {
                    if (guard && onFinished && !(cancelToken && cancelToken->load()))
                    {
                        onFinished(result);
                    }
                },
                Qt::QueuedConnection
            );
        }
    }).detach();
}
