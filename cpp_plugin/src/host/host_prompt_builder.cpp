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

#include "host/host_prompt_builder.h"

#include <QColor>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPen>
#include <QStringList>

#include "daz/daz_bridge_service.h"
#include "host/mcp_hub.h"

namespace {

bool isImageFile(const QString& path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "webp";
}

QString createGriddedReferenceImage(const QString& sourcePath)
{
    QImage img(sourcePath);
    if (img.isNull())
    {
        return sourcePath;
    }

    QImage canvas = img.convertToFormat(QImage::Format_RGBA8888);
    const int w = canvas.width();
    const int h = canvas.height();
    if (w < 64 || h < 64)
    {
        return sourcePath;
    }

    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const QPen gridPen(QColor(70, 140, 235, 190), std::max(1, w / 480));
    p.setPen(gridPen);
    const double fracs[3] = {0.25, 0.50, 0.75};
    for (int i = 0; i < 3; ++i)
    {
        const int gx = static_cast<int>(std::round(w * fracs[i]));
        const int gy = static_cast<int>(std::round(h * fracs[i]));
        p.drawLine(gx, 0, gx, h);
        p.drawLine(0, gy, w, gy);
    }

    QFont font = p.font();
    font.setBold(true);
    font.setPixelSize(std::max(13, h / 38));
    p.setFont(font);

    auto drawBadge = [&](int x, int y, const QString& text) {
        const QRect br = p.fontMetrics().boundingRect(text).adjusted(-5, -2, 5, 2);
        QRect box(x, y, br.width(), br.height());
        if (box.right() > w - 4)
        {
            box.moveRight(w - 4);
        }
        if (box.bottom() > h - 4)
        {
            box.moveBottom(h - 4);
        }
        p.fillRect(box, QColor(18, 28, 44, 200));
        p.setPen(QColor(235, 245, 255));
        p.drawText(box, Qt::AlignCenter, text);
    };

    for (int i = 0; i < 3; ++i)
    {
        const int gx = static_cast<int>(std::round(w * fracs[i]));
        const int gy = static_cast<int>(std::round(h * fracs[i]));
        drawBadge(gx + 4, 6, QString("u=%1").arg(fracs[i], 0, 'f', 2));
        drawBadge(6, gy + 4, QString("v=%1").arg(fracs[i], 0, 'f', 2));
    }
    drawBadge(6, 6, QStringLiteral("VIEWER LEFT (u<0.5)"));
    drawBadge(w - 190, 6, QStringLiteral("VIEWER RIGHT (u>0.5)"));
    p.end();

    const QString cacheDir = QDir::tempPath() + QStringLiteral("/daz_ai_host_grid");
    QDir().mkpath(cacheDir);
    const QFileInfo fi(sourcePath);
    const QByteArray key = QCryptographicHash::hash(
        (fi.absoluteFilePath() + QString::number(fi.lastModified().toMSecsSinceEpoch())).toUtf8(),
        QCryptographicHash::Sha1
    ).toHex().left(12);
    const QString outPath = QString("%1/grid_%2.png").arg(cacheDir, QString::fromLatin1(key));
    if (canvas.save(outPath, "PNG"))
    {
        return outPath;
    }
    return sourcePath;
}

bool isPosingIntent(const QString& userText, bool hasImageAttachments)
{
    if (hasImageAttachments)
    {
        return true;
    }
    const QString lower = userText.toLower();
    const QStringList keywords{
        "pose", "sketch", "figure", "genesis", "character", "model",
        "arm", "hand", "leg", "head", "camera", "viewport", "render"
    };
    for (const QString& kw : keywords)
    {
        if (lower.contains(kw))
        {
            return true;
        }
    }
    return false;
}

} // namespace

QString HostPromptBuilder::buildEffectiveSystemPrompt(
    const AgentSettings& settings,
    const McpHub* mcpHub,
    const QString& userText,
    bool hasImageAttachments)
{
    QStringList sections;

    if (!settings.systemPrompt.trimmed().isEmpty())
    {
        sections.append(settings.systemPrompt.trimmed());
    }

    if (mcpHub)
    {
        const QString roster = mcpHub->buildCapabilityRosterPrompt();
        if (!roster.isEmpty())
        {
            sections.append(roster);
        }

        if (mcpHub->hasServer(QStringLiteral("sketch2pose")) && isPosingIntent(userText, hasImageAttachments))
        {
            sections.append(QStringLiteral(
                "[2D-to-3D Pose & Landmark Extraction Spec]\n"
                "Translate the attached 2D sketch or photo into accurate normalized `[u, v]` (0..1 left-to-right, top-to-bottom) landmarks + 3D cues:\n"
                "1. ANATOMICAL SIDES & X-RAY: `r_*` = subject's anatomical RIGHT; `l_*` = subject's anatomical LEFT (on front/3-quarter views, viewer-left `u < 0.5` is `r_*` and viewer-right `u > 0.5` is `l_*`). Ignore flowing hair, loose clothing, and drapery — trace solid body structure.\n"
                "2. INTERNAL PIVOTS vs SURFACE LANDMARKS:\n"
                "   - `*_shoulder`, `*_hip`, `*_elbow`, `*_wrist`, `*_knee`, `*_ankle` = INTERNAL ball-socket / hinge joint centers inside the body silhouette (never outer skin edges).\n"
                "   - `chest` = upper sternum notch; `hip` = pelvis center; `neck_base` = base of neck.\n"
                "   - Face (ONLY 4 smart landmarks): mark `head_top` (crown of skull), `ear_l` or `ear_r` (visible ear canal opening), `nose` (nose tip), and `chin` (chin tip). Add `eye_l`/`eye_r` ONLY if neither ear is visible on a straight-on front view. Do NOT emit `head`, `brow`, or `cheekbone`.\n"
                "   - Extremities: mark ALL 5 visible digit tips per hand (`*_thumb_tip`, `*_index_tip`, `*_mid_tip`, `*_ring_tip`, `*_pinky_tip`) and `*_toe` on visible feet.\n"
                "3. FRAMING & OCCLUSION: Set `framing` (`\"bust\"`, `\"upper_body\"`, or `\"full_body\"`) accurately and OMIT off-screen joints completely (never guess off-screen legs on a bust/upper-body image). Mark uncertain/hidden joints in `visibility` (`\"visible\"`, `\"occluded\"`, `\"guess\"`).\n"
                "4. SINGLE EXTRACTION CALL: If `[Scene Context]` shows `Active Figures: NONE`, load one via `sketch2pose__list_content_models` + `sketch2pose__select_or_load_model` ONCE. Otherwise call `sketch2pose__annotate_sketch_keypoints` ONCE passing `sketch_path=<original path>`, `keypoints`, `visibility`, `framing`, `pose_intent` (`head_pitch_deg`, `torso_pitch_deg`, `torso_tilt_on_screen_deg`, `head_facing_on_screen`, `head_tilt_on_screen_deg`), `depth_hints` (`{\"right_arm\": {\"elbow_toward_camera\": bool, \"hand_toward_camera\": bool, \"palm_toward_camera\": bool}, ...}`), `yaw_deg` (0=front, +90=faces viewer-left, -90=faces viewer-right, 180=back), and `pitch_deg` (<0=worm's-eye). Then STOP."
            ));
        }
    }

    return sections.join(QStringLiteral("\n\n"));
}

PreparedUserTurn HostPromptBuilder::prepareUserTurnForProvider(
    const QString& rawUserText,
    const QStringList& attachmentPaths,
    const McpHub* mcpHub)
{
    PreparedUserTurn out;
    out.providerUserText = rawUserText;
    out.providerAttachmentPaths = attachmentPaths;

    bool hasImages = false;
    for (int i = 0; i < out.providerAttachmentPaths.size(); ++i)
    {
        if (isImageFile(out.providerAttachmentPaths[i]))
        {
            hasImages = true;
            if (mcpHub && mcpHub->hasServer(QStringLiteral("sketch2pose")))
            {
                out.providerAttachmentPaths[i] = createGriddedReferenceImage(out.providerAttachmentPaths[i]);
            }
        }
    }

    if (!mcpHub || !mcpHub->hasServer(QStringLiteral("sketch2pose")) || !isPosingIntent(rawUserText, hasImages))
    {
        return out;
    }

    const QJsonObject status = DazBridgeService::instance().executeCommand(QStringLiteral("get_status"), QJsonObject());
    const QJsonArray figures = status.value(QStringLiteral("figures")).toArray();

    QStringList ctxLines;
    ctxLines.append(QStringLiteral("[Scene Context — Auto-Prepared]"));
    if (figures.isEmpty())
    {
        ctxLines.append(QStringLiteral("- Active Figures: NONE (call `sketch2pose__list_content_models` + `sketch2pose__select_or_load_model` once)."));
    }
    else
    {
        QStringList figNames;
        for (const QJsonValue& fv : figures)
        {
            const QJsonObject fo = fv.toObject();
            figNames.append(QString("%1 (label=%2)").arg(fo.value("name").toString(), fo.value("label").toString()));
        }
        ctxLines.append(QString("- Active Figures: %1").arg(figNames.join(QStringLiteral(", "))));

        const QJsonObject jointsRes = DazBridgeService::instance().executeCommand(
            QStringLiteral("get_joint_positions"),
            QJsonObject{{QStringLiteral("bones"), QJsonArray{
                QStringLiteral("head"), QStringLiteral("spine4"), QStringLiteral("l_hand"), QStringLiteral("r_hand")
            }}}
        );
        const QJsonObject ps = jointsRes.value(QStringLiteral("poseSummary")).toObject();
        if (!ps.isEmpty())
        {
            ctxLines.append(QString("- Current Pose Summary: %1").arg(
                QString::fromUtf8(QJsonDocument(ps).toJson(QJsonDocument::Compact))
            ));
        }
    }

    if (hasImages)
    {
        ctxLines.append(QStringLiteral("- Attached image has a labeled (u, v) coordinate grid overlaid (0.25 / 0.50 / 0.75). Trace ONLY visible solid anatomy (`*_shoulder`/`*_hip` at internal pivots; use the 4 smart head landmarks `head_top`, `ear_l`/`ear_r`, `nose`, `chin` plus 5 fingertips per visible hand). Pass the original file path to `annotate_sketch_keypoints` along with `framing`, `pose_intent`, `depth_hints`, `yaw_deg`, and `pitch_deg`."));
    }

    out.providerUserText += QStringLiteral("\n\n") + ctxLines.join(QStringLiteral("\n"));
    return out;
}
