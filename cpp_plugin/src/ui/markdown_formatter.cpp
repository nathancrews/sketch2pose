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

#include "ui/markdown_formatter.h"

#include <QRegularExpression>
#include <QStringList>

QString MarkdownFormatter::formatInline(QString line)
{
    line = line.toHtmlEscaped();

    static const QRegularExpression codeRx("`([^`]+)`");
    line.replace(
        codeRx,
        "<code style='background-color:#0c1017; color:#7dd3fc; padding:1px 4px; font-family:Consolas;'>\\1</code>"
    );

    static const QRegularExpression boldRx("\\*\\*([^*]+)\\*\\*");
    line.replace(boldRx, "<b style='color:#f8fafc;'>\\1</b>");

    static const QRegularExpression italicRx("(^|\\s)\\*([^*]+)\\*");
    line.replace(italicRx, "\\1<i>\\2</i>");

    return line;
}

QString MarkdownFormatter::toHtml(const QString& markdown)
{
    const QStringList lines = markdown.split('\n');
    QStringList htmlLines;
    bool inCodeBlock = false;
    QStringList codeLines;

    for (QString rawLine : lines)
    {
        if (!rawLine.isEmpty() && rawLine.endsWith('\r'))
        {
            rawLine.chop(1);
        }

        const QString trimmed = rawLine.trimmed();
        if (trimmed.startsWith("```"))
        {
            if (!inCodeBlock)
            {
                inCodeBlock = true;
                codeLines.clear();
            }
            else
            {
                inCodeBlock = false;
                htmlLines.append(
                    QString("<pre style='background-color:#0c1017; color:#cbd5e1; padding:6px 8px; "
                            "border:1px solid #1f2836; border-radius:4px; font-family:Consolas; font-size:11px;'>%1</pre>")
                        .arg(codeLines.join("\n").toHtmlEscaped())
                );
            }
            continue;
        }

        if (inCodeBlock)
        {
            codeLines.append(rawLine);
            continue;
        }

        if (trimmed.startsWith("### "))
        {
            htmlLines.append(
                QString("<div style='font-weight:700; color:#f1f5f9; margin-top:6px; margin-bottom:2px;'>%1</div>")
                    .arg(formatInline(trimmed.mid(4)))
            );
        }
        else if (trimmed.startsWith("## "))
        {
            htmlLines.append(
                QString("<div style='font-size:13px; font-weight:700; color:#f8fafc; margin-top:6px; margin-bottom:2px;'>%1</div>")
                    .arg(formatInline(trimmed.mid(3)))
            );
        }
        else if (trimmed.startsWith("# "))
        {
            htmlLines.append(
                QString("<div style='font-size:14px; font-weight:700; color:#ffffff; margin-top:6px; margin-bottom:3px;'>%1</div>")
                    .arg(formatInline(trimmed.mid(2)))
            );
        }
        else if (trimmed.startsWith("- ") || trimmed.startsWith("* "))
        {
            htmlLines.append(
                QString("<div style='margin-left:10px; margin-bottom:2px;'>&bull; %1</div>")
                    .arg(formatInline(trimmed.mid(2)))
            );
        }
        else if (trimmed.isEmpty())
        {
            htmlLines.append("<div style='height:5px;'></div>");
        }
        else
        {
            htmlLines.append(QString("<div style='margin-bottom:2px;'>%1</div>").arg(formatInline(rawLine)));
        }
    }

    if (inCodeBlock && !codeLines.isEmpty())
    {
        htmlLines.append(
            QString("<pre style='background-color:#0c1017; color:#cbd5e1; padding:6px 8px; "
                    "font-family:Consolas; font-size:11px;'>%1</pre>")
                .arg(codeLines.join("\n").toHtmlEscaped())
        );
    }

    return QString("<div style='color:#e6edf3; font-size:12px; line-height:1.38;'>%1</div>").arg(htmlLines.join(""));
}
