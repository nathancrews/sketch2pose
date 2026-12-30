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

#include "ui/keypoint_editor_dialog.h"
#include "daz/daz_bridge_service.h"

#include "dzapp.h"
#include "dzmainwindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QScreen>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

#include "ui/host_theme.h"

namespace {

QString formatJointLabel(const QString& key)
{
    QString s = key;
    if (s.endsWith(QStringLiteral("_tip")))
    {
        s.chop(4);
    }
    return s.toUpper();
}

QMap<QString, QPointF> jsonToKeypointMap(const QJsonObject& obj)
{
    QMap<QString, QPointF> out;
    for (auto it = obj.begin(); it != obj.end(); ++it)
    {
        const QJsonArray arr = it.value().toArray();
        if (arr.size() >= 2)
        {
            out[it.key()] = QPointF(
                std::clamp(arr[0].toDouble(), 0.0, 1.0),
                std::clamp(arr[1].toDouble(), 0.0, 1.0)
            );
        }
    }
    return out;
}

QString keypointHelp(const QString& name)
{
    static const QMap<QString, QString> help{
        {"head", "center of the skull (halfway between crown and chin)"},
        {"head_top", "top of the skull/hairline"},
        {"nose", "tip of the nose"},
        {"chin", "tip of the chin"},
        {"cheekbone", "cheek bone on the side nearest the viewer"},
        {"ear", "ear canal opening on the side nearest the viewer"},
        {"ear_l", "left ear canal opening"},
        {"ear_r", "right ear canal opening"},
        {"eye_l", "center of the figure's LEFT eye"},
        {"eye_r", "center of the figure's RIGHT eye"},
        {"brow", "brow ridge on the midline, between the eyes"},
        {"neck_base", "base of the neck (C7 / collar notch)"},
        {"chest", "upper sternum, centered between shoulder joints"},
        {"hip", "center of the pelvis"},
        {"l_hip", "left hip joint pivot (internal)"},
        {"r_hip", "right hip joint pivot (internal)"},
        {"l_shoulder", "left shoulder JOINT pivot (internal, not outer skin edge)"},
        {"r_shoulder", "right shoulder JOINT pivot (internal, not outer skin edge)"},
        {"l_elbow", "center of the left elbow joint"},
        {"r_elbow", "center of the right elbow joint"},
        {"l_wrist", "center of the left wrist joint"},
        {"r_wrist", "center of the right wrist joint"},
        {"l_knee", "center of the left knee"},
        {"r_knee", "center of the right knee"},
        {"l_ankle", "center of the left ankle"},
        {"r_ankle", "center of the right ankle"},
        {"l_toe", "tip of the left big toe"},
        {"r_toe", "tip of the right big toe"}
    };
    if (help.contains(name))
    {
        return help.value(name);
    }
    if (name.endsWith("_tip"))
    {
        return QString("very tip of that finger (%1)").arg(name.left(1) == "l" ? "left hand" : "right hand");
    }
    return QString();
}

QString rotationHint(const QString& bone)
{
    const bool left = bone.startsWith("l_");
    const QString core = (bone.startsWith("l_") || bone.startsWith("r_")) ? bone.mid(2) : bone;
    if (core.startsWith("spine") || core == "hip" || core == "pelvis")
    {
        return "X: + bend forward, - arch back | Y: + twist toward figure-left | Z: + side-bend toward figure-right";
    }
    if (core.startsWith("neck") || core == "head")
    {
        return "X: + chin down, - chin up | Y: + turn toward figure-left | Z: + tilt toward figure-right";
    }
    if (core == "shoulder")
    {
        return left ? "Y: + pull back | Z: + shrug up" : "Y: + push forward | Z: - shrug up";
    }
    if (core == "upperarm")
    {
        return left
            ? "X: twist | Y: + swing back, - forward | Z: + raise out, - lower"
            : "X: twist | Y: + swing forward, - back | Z: - raise out, + lower";
    }
    if (core == "forearm")
    {
        return left ? "X: palm twist | Y: - bends elbow, + straightens" : "X: palm twist | Y: + bends elbow, - straightens";
    }
    if (core == "hand")
    {
        return "wrist: X small twist | Y bend sideways | Z bend up/down";
    }
    if (core == "thigh")
    {
        return "X: + leg back, - leg forward | Y: twist | Z: + out to side (left)";
    }
    if (core == "shin")
    {
        return "X: + bends the knee";
    }
    if (core == "foot")
    {
        return "X: + toes down, - toes up";
    }
    return QStringLiteral("see docs/ROTATION_DICTIONARY.md");
}

} // namespace

KeypointCanvasWidget::KeypointCanvasWidget(
    const QImage& image,
    const QMap<QString, QPointF>& initialKeypoints,
    QWidget* parent)
    : QWidget(parent)
    , m_image(image)
    , m_keypoints(initialKeypoints)
{
    setMouseTracking(true);
    setMinimumSize(380, 380);
}

void KeypointCanvasWidget::setKeypoints(const QMap<QString, QPointF>& kps)
{
    m_keypoints = kps;
    m_activeJoint.clear();
    update();
}

void KeypointCanvasWidget::setPendingAddJoint(const QString& jointName)
{
    m_pendingAddJoint = jointName;
    if (!m_pendingAddJoint.isEmpty())
    {
        emit statusChanged(QString("Click anywhere on the sketch to place '%1'.").arg(m_pendingAddJoint));
    }
}

void KeypointCanvasWidget::setShowThroughLines(bool show)
{
    m_showThroughLines = show;
    update();
}

void KeypointCanvasWidget::setShowLabels(bool show)
{
    m_showLabels = show;
    update();
}

void KeypointCanvasWidget::setZoom(double zoom, const QPointF& anchor)
{
    const double clamped = std::clamp(zoom, 1.0, 8.0);
    if (std::abs(clamped - m_zoom) < 1e-4)
    {
        return;
    }
    const QPointF focus = anchor.isNull() ? QPointF(width() * 0.5, height() * 0.5) : anchor;
    const QPointF uv = widgetToUv(focus);
    m_zoom = clamped;
    if (m_zoom <= 1.001)
    {
        m_zoom = 1.0;
        m_pan = QPointF(0.0, 0.0);
    }
    else
    {
        const QRectF newRect = imageDrawRect();
        const QPointF after(newRect.left() + uv.x() * newRect.width(), newRect.top() + uv.y() * newRect.height());
        m_pan += (focus - after);
    }
    emit zoomChanged(m_zoom);
    update();
}

void KeypointCanvasWidget::resetView()
{
    m_zoom = 1.0;
    m_pan = QPointF(0.0, 0.0);
    emit zoomChanged(m_zoom);
    update();
}

QRectF KeypointCanvasWidget::imageDrawRect() const
{
    if (m_image.isNull() || width() <= 4 || height() <= 4)
    {
        return QRectF(0, 0, width(), height());
    }
    const double iw = m_image.width();
    const double ih = m_image.height();
    const double baseScale = std::min((width() - 16.0) / iw, (height() - 16.0) / ih);
    const double dw = iw * baseScale * m_zoom;
    const double dh = ih * baseScale * m_zoom;
    return QRectF((width() - dw) * 0.5 + m_pan.x(), (height() - dh) * 0.5 + m_pan.y(), dw, dh);
}

QPointF KeypointCanvasWidget::uvToWidget(const QPointF& uv) const
{
    const QRectF r = imageDrawRect();
    return QPointF(r.left() + uv.x() * r.width(), r.top() + uv.y() * r.height());
}

QPointF KeypointCanvasWidget::widgetToUv(const QPointF& pos) const
{
    const QRectF r = imageDrawRect();
    const double u = std::clamp((pos.x() - r.left()) / std::max(1.0, r.width()), 0.0, 1.0);
    const double v = std::clamp((pos.y() - r.top()) / std::max(1.0, r.height()), 0.0, 1.0);
    return QPointF(u, v);
}

QString KeypointCanvasWidget::hitTestJoint(const QPointF& pos) const
{
    QString bestName;
    double bestDistSq = 18.0 * 18.0;
    for (auto it = m_keypoints.begin(); it != m_keypoints.end(); ++it)
    {
        const QPointF pt = uvToWidget(it.value());
        const double dx = pt.x() - pos.x();
        const double dy = pt.y() - pos.y();
        const double d2 = dx * dx + dy * dy;
        if (d2 < bestDistSq)
        {
            bestDistSq = d2;
            bestName = it.key();
        }
    }
    return bestName;
}

void KeypointCanvasWidget::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.fillRect(rect(), QColor(12, 16, 23));

    const QRectF r = imageDrawRect();
    if (!m_image.isNull())
    {
        p.drawImage(r, m_image);
    }

    p.setPen(QPen(QColor(80, 140, 225, 160), 1));
    for (double f : {0.25, 0.50, 0.75})
    {
        const double gx = r.left() + f * r.width();
        const double gy = r.top() + f * r.height();
        p.drawLine(QPointF(gx, r.top()), QPointF(gx, r.bottom()));
        p.drawLine(QPointF(r.left(), gy), QPointF(r.right(), gy));
    }

    auto drawChain = [&](const QStringList& names, const QColor& col, double width = 2.4) {
        QList<QPointF> pts;
        for (const QString& n : names)
        {
            if (m_keypoints.contains(n))
            {
                pts.append(uvToWidget(m_keypoints.value(n)));
            }
        }
        if (pts.size() >= 2)
        {
            p.setPen(QPen(QColor(15, 23, 42, 200), width + 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            for (int i = 0; i + 1 < pts.size(); ++i)
            {
                p.drawLine(pts[i], pts[i + 1]);
            }
            p.setPen(QPen(col, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            for (int i = 0; i + 1 < pts.size(); ++i)
            {
                p.drawLine(pts[i], pts[i + 1]);
            }
        }
    };

    if (m_showThroughLines)
    {
        drawChain({"hip", "chest", "neck_base", m_keypoints.contains("head_top") ? QStringLiteral("head_top") : QStringLiteral("head")}, QColor(255, 220, 60), 2.8);
        drawChain({"r_shoulder", "chest", "l_shoulder"}, QColor(255, 205, 80), 2.6);
        drawChain({"r_hip", "hip", "l_hip"}, QColor(255, 205, 80), 2.4);

        // Clean 4-point smart head kite (crown, ear, nose, chin -> captures turn, pitch, and tilt)
        drawChain({"head_top", "nose", "chin"}, QColor(255, 165, 95), 2.2);
        drawChain({"head_top", "ear_l", "chin"}, QColor(255, 165, 95), 1.8);
        drawChain({"head_top", "ear_r", "chin"}, QColor(255, 165, 95), 1.8);
        drawChain({"ear_l", "nose"}, QColor(255, 165, 95), 1.8);
        drawChain({"ear_r", "nose"}, QColor(255, 165, 95), 1.8);
        drawChain({"eye_r", "nose", "eye_l"}, QColor(255, 165, 95), 1.6);

        drawChain({"r_shoulder", "r_elbow", "r_wrist", "r_fingertip"}, QColor(0, 220, 255), 2.6);
        drawChain({"r_wrist", "r_thumb_tip"}, QColor(0, 200, 255), 1.7);
        drawChain({"r_wrist", "r_index_tip"}, QColor(0, 200, 255), 1.7);
        drawChain({"r_wrist", "r_mid_tip"}, QColor(0, 200, 255), 1.7);
        drawChain({"r_wrist", "r_ring_tip"}, QColor(0, 200, 255), 1.7);
        drawChain({"r_wrist", "r_pinky_tip"}, QColor(0, 200, 255), 1.7);

        drawChain({"l_shoulder", "l_elbow", "l_wrist", "l_fingertip"}, QColor(50, 240, 120), 2.6);
        drawChain({"l_wrist", "l_thumb_tip"}, QColor(50, 240, 120), 1.7);
        drawChain({"l_wrist", "l_index_tip"}, QColor(50, 240, 120), 1.7);
        drawChain({"l_wrist", "l_mid_tip"}, QColor(50, 240, 120), 1.7);
        drawChain({"l_wrist", "l_ring_tip"}, QColor(50, 240, 120), 1.7);
        drawChain({"l_wrist", "l_pinky_tip"}, QColor(50, 240, 120), 1.7);

        drawChain({m_keypoints.contains("r_hip") ? QStringLiteral("r_hip") : QStringLiteral("hip"), "r_knee", "r_ankle", "r_toe"}, QColor(0, 220, 255), 2.4);
        drawChain({m_keypoints.contains("l_hip") ? QStringLiteral("l_hip") : QStringLiteral("hip"), "l_knee", "l_ankle", "l_toe"}, QColor(50, 240, 120), 2.4);
    }

    QFont font = p.font();
    font.setBold(true);
    font.setPointSize(8);
    p.setFont(font);

    for (auto it = m_keypoints.begin(); it != m_keypoints.end(); ++it)
    {
        const QPointF pt = uvToWidget(it.value());
        const bool isActive = (it.key() == m_activeJoint || it.key() == m_hoverJoint);
        p.setPen(QPen(QColor(15, 23, 42, 220), 1.8));
        p.setBrush(isActive ? QColor(251, 191, 36) : QColor(34, 197, 94));
        p.drawEllipse(pt, isActive ? 7.5 : 5.5, isActive ? 7.5 : 5.5);
    }

    for (auto it = m_keypoints.begin(); it != m_keypoints.end(); ++it)
    {
        const bool isActive = (it.key() == m_activeJoint || it.key() == m_hoverJoint);
        if (!m_showLabels && !isActive)
        {
            continue;
        }
        const QPointF pt = uvToWidget(it.value());
        const QString lbl = formatJointLabel(it.key());
        const QRect br = p.fontMetrics().boundingRect(lbl).adjusted(-4, -1, 4, 1);
        QRect box(static_cast<int>(pt.x() + 9), static_cast<int>(pt.y() - br.height() / 2), br.width(), br.height());
        if (box.right() > width() - 4)
        {
            box.moveRight(static_cast<int>(pt.x() - 9));
        }
        p.fillRect(box, QColor(15, 23, 42, isActive ? 225 : 95));
        p.setPen(isActive ? QColor(251, 191, 36) : QColor(220, 255, 220, 210));
        p.drawText(box, Qt::AlignCenter, lbl);
    }
}

void KeypointCanvasWidget::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::RightButton)
    {
        const QString hit = hitTestJoint(event->position());
        if (!hit.isEmpty())
        {
            m_keypoints.remove(hit);
            if (m_activeJoint == hit)
            {
                m_activeJoint.clear();
            }
            if (m_hoverJoint == hit)
            {
                m_hoverJoint.clear();
            }
            emit keypointsModified();
            emit statusChanged(QString("Removed '%1'. Click 'Apply Modified 2D Keypoints to 3D Pose' to update.").arg(hit));
            update();
            return;
        }
        m_panning = true;
        m_lastPanPos = event->position();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (event->button() == Qt::MiddleButton)
    {
        m_panning = true;
        m_lastPanPos = event->position();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (event->button() != Qt::LeftButton)
    {
        return;
    }
    if (!m_pendingAddJoint.isEmpty())
    {
        const QPointF uv = widgetToUv(event->position());
        m_keypoints[m_pendingAddJoint] = uv;
        m_activeJoint = m_pendingAddJoint;
        m_dragStartUv = uv;
        const QString added = m_pendingAddJoint;
        m_pendingAddJoint.clear();
        emit jointAdded(added);
        emit keypointsModified();
        emit statusChanged(QString("Placed %1 at [%2, %3]. Click 'Apply Modified 2D Keypoints to 3D Pose' to update.")
            .arg(added)
            .arg(uv.x(), 0, 'f', 3)
            .arg(uv.y(), 0, 'f', 3));
        update();
        return;
    }

    m_activeJoint = hitTestJoint(event->position());
    if (!m_activeJoint.isEmpty())
    {
        const QPointF uv = m_keypoints.value(m_activeJoint);
        m_dragStartUv = uv;
        const QString help = keypointHelp(m_activeJoint);
        emit statusChanged(QString("%1 [%2, %3]%4")
            .arg(m_activeJoint)
            .arg(uv.x(), 0, 'f', 3)
            .arg(uv.y(), 0, 'f', 3)
            .arg(help.isEmpty() ? QString() : QString(" = %1").arg(help)));
        update();
    }
}

void KeypointCanvasWidget::mouseMoveEvent(QMouseEvent* event)
{
    if (m_panning)
    {
        const QPointF delta = event->position() - m_lastPanPos;
        m_lastPanPos = event->position();
        m_pan += delta;
        update();
        return;
    }
    if (!m_activeJoint.isEmpty() && (event->buttons() & Qt::LeftButton))
    {
        const QPointF uv = widgetToUv(event->position());
        m_keypoints[m_activeJoint] = uv;
        emit statusChanged(QString("Dragging %1: [%2, %3]")
            .arg(m_activeJoint)
            .arg(uv.x(), 0, 'f', 3)
            .arg(uv.y(), 0, 'f', 3));
        update();
        return;
    }
    const QString hovered = hitTestJoint(event->position());
    if (hovered != m_hoverJoint)
    {
        m_hoverJoint = hovered;
        update();
    }
}

void KeypointCanvasWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if ((event->button() == Qt::RightButton || event->button() == Qt::MiddleButton) && m_panning)
    {
        m_panning = false;
        unsetCursor();
        return;
    }
    if (event->button() == Qt::LeftButton && !m_activeJoint.isEmpty())
    {
        const QString joint = m_activeJoint;
        const QPointF uv = m_keypoints.value(joint);
        m_activeJoint.clear();
        update();
        if (std::abs(uv.x() - m_dragStartUv.x()) > 1e-4 || std::abs(uv.y() - m_dragStartUv.y()) > 1e-4)
        {
            emit keypointsModified();
        }
        else
        {
            emit statusChanged(QString("Selected %1 [%2, %3].")
                .arg(joint)
                .arg(uv.x(), 0, 'f', 3)
                .arg(uv.y(), 0, 'f', 3));
        }
    }
}

void KeypointCanvasWidget::wheelEvent(QWheelEvent* event)
{
    const double steps = event->angleDelta().y() / 120.0;
    if (std::abs(steps) > 0.01)
    {
        const double factor = std::pow(1.20, steps);
        setZoom(m_zoom * factor, event->position());
    }
    event->accept();
}

ModelPreviewWidget::ModelPreviewWidget(
    const QImage& modelImage,
    const QMap<QString, QPointF>& targetKeypoints,
    const QMap<QString, QPointF>& actualKeypoints,
    QWidget* parent)
    : QWidget(parent)
    , m_image(modelImage)
    , m_targets(targetKeypoints)
    , m_actuals(actualKeypoints)
{
    setMouseTracking(true);
    setMinimumSize(380, 380);
}

void ModelPreviewWidget::updateSnapshot(
    const QImage& modelImage,
    const QMap<QString, QPointF>& targetKeypoints,
    const QMap<QString, QPointF>& actualKeypoints)
{
    m_image = modelImage;
    m_targets = targetKeypoints;
    m_actuals = actualKeypoints;
    m_activeJoint.clear();
    update();
}

QRectF ModelPreviewWidget::imageDrawRect() const
{
    if (m_image.isNull() || width() <= 4 || height() <= 4)
    {
        return QRectF(0, 0, width(), height());
    }
    const double iw = m_image.width();
    const double ih = m_image.height();
    const double scale = std::min((width() - 12.0) / iw, (height() - 12.0) / ih);
    const double dw = iw * scale;
    const double dh = ih * scale;
    return QRectF((width() - dw) * 0.5, (height() - dh) * 0.5, dw, dh);
}

QPointF ModelPreviewWidget::uvToWidget(const QPointF& uv) const
{
    const QRectF r = imageDrawRect();
    return QPointF(r.left() + uv.x() * r.width(), r.top() + uv.y() * r.height());
}

QPointF ModelPreviewWidget::widgetToUv(const QPointF& pos) const
{
    const QRectF r = imageDrawRect();
    const double u = std::clamp((pos.x() - r.left()) / std::max(1.0, r.width()), 0.0, 1.0);
    const double v = std::clamp((pos.y() - r.top()) / std::max(1.0, r.height()), 0.0, 1.0);
    return QPointF(u, v);
}

QString ModelPreviewWidget::hitTestActualJoint(const QPointF& pos) const
{
    QString bestName;
    double bestDistSq = 18.0 * 18.0;
    for (auto it = m_actuals.begin(); it != m_actuals.end(); ++it)
    {
        const QPointF pt = uvToWidget(it.value());
        const double dx = pt.x() - pos.x();
        const double dy = pt.y() - pos.y();
        const double d2 = dx * dx + dy * dy;
        if (d2 < bestDistSq)
        {
            bestDistSq = d2;
            bestName = it.key();
        }
    }
    return bestName;
}

void ModelPreviewWidget::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.fillRect(rect(), QColor(12, 16, 23));

    const QRectF r = imageDrawRect();
    if (!m_image.isNull())
    {
        p.drawImage(r, m_image);
    }
    else
    {
        p.setPen(QColor(148, 163, 184));
        p.drawText(rect().adjusted(20, 20, -20, -20), Qt::AlignCenter | Qt::TextWordWrap,
            "No solved 3D view yet.\nLoad a figure in the scene if needed, then click\n'Apply Modified 2D Keypoints to 3D Pose'.");
        return;
    }

    QFont font = p.font();
    font.setBold(true);
    font.setPointSize(8);
    p.setFont(font);
    for (auto it = m_actuals.begin(); it != m_actuals.end(); ++it)
    {
        const QPointF pt = uvToWidget(it.value());
        const bool isActive = (it.key() == m_activeJoint || it.key() == m_hoverJoint);
        p.setPen(QPen(QColor(15, 23, 42, 220), 1.6));
        p.setBrush(isActive ? QColor(251, 191, 36) : QColor(249, 115, 22));
        p.drawEllipse(pt, isActive ? 7.5 : 5.2, isActive ? 7.5 : 5.2);
        if (isActive)
        {
            const QString lbl = formatJointLabel(it.key());
            const QRect br = p.fontMetrics().boundingRect(lbl).adjusted(-4, -1, 4, 1);
            QRect box(static_cast<int>(pt.x() + 9), static_cast<int>(pt.y() - br.height() / 2), br.width(), br.height());
            if (box.right() > width() - 4)
            {
                box.moveRight(static_cast<int>(pt.x() - 9));
            }
            p.fillRect(box, QColor(15, 23, 42, 225));
            p.setPen(QColor(251, 191, 36));
            p.drawText(box, Qt::AlignCenter, lbl);
        }
    }
}

void ModelPreviewWidget::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
    {
        return;
    }
    m_activeJoint = hitTestActualJoint(event->position());
    if (!m_activeJoint.isEmpty())
    {
        const QPointF uv = m_actuals.value(m_activeJoint);
        emit statusChanged(QString("3D drag '%1' [%2, %3] -> release to move the 3D joint.")
            .arg(m_activeJoint)
            .arg(uv.x(), 0, 'f', 3)
            .arg(uv.y(), 0, 'f', 3));
        update();
    }
}

void ModelPreviewWidget::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_activeJoint.isEmpty() && (event->buttons() & Qt::LeftButton))
    {
        const QPointF uv = widgetToUv(event->position());
        m_actuals[m_activeJoint] = uv;
        emit statusChanged(QString("Moving 3D '%1' -> [%2, %3]...")
            .arg(m_activeJoint)
            .arg(uv.x(), 0, 'f', 3)
            .arg(uv.y(), 0, 'f', 3));
        update();
        return;
    }
    const QString hovered = hitTestActualJoint(event->position());
    if (hovered != m_hoverJoint)
    {
        m_hoverJoint = hovered;
        update();
    }
}

void ModelPreviewWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && !m_activeJoint.isEmpty())
    {
        const QString joint = m_activeJoint;
        const QPointF uv = widgetToUv(event->position());
        m_actuals[joint] = uv;
        m_activeJoint.clear();
        update();
        emit jointDragged(joint, uv);
    }
}

KeypointEditorDialog::KeypointEditorDialog(
    const QString& docPath,
    const QJsonObject& poseDoc,
    const QString& modelPreviewPath,
    const QJsonObject& actualLandmarks,
    QWidget* parent)
    : QDialog(parent)
    , m_docPath(docPath)
    , m_doc(poseDoc)
    , m_sketchPath(poseDoc.value("sketch_path").toString())
    , m_initialMap(jsonToKeypointMap(poseDoc.value("keypoints").toObject()))
    , m_modelPreviewPath(modelPreviewPath)
    , m_actualMap(jsonToKeypointMap(actualLandmarks))
{
    setWindowTitle("S2P Pose Editor — 2D Keypoints vs 3D Model");
    setStyleSheet(HostTheme::paneStyleSheet() + QStringLiteral("QDialog { background-color: #0f141b; color: #e6edf3; }"));
    QSize targetSize(1260, 740);
    if (QScreen* scr = QGuiApplication::primaryScreen())
    {
        const QRect avail = scr->availableGeometry();
        targetSize.setWidth(std::min(1260, std::max(960, avail.width() - 40)));
        targetSize.setHeight(std::min(740, std::max(600, avail.height() - 40)));
    }
    resize(targetSize);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(7);

    auto* topBar = new QHBoxLayout();
    auto* hint = new QLabel("2D Reference (drag green dots, right-click removes):", this);
    hint->setStyleSheet("color: #dbe4ef; font-weight: 600;");
    topBar->addWidget(hint, 1);

    m_addJointCombo = new QComboBox(this);
    m_addJointCombo->addItems({
        "Add / Move Joint...",
        "head_top", "ear_l", "ear_r", "nose", "chin", "eye_l", "eye_r",
        "neck_base", "chest", "hip", "l_hip", "r_hip",
        "r_shoulder", "r_elbow", "r_wrist",
        "r_thumb_tip", "r_index_tip", "r_mid_tip", "r_ring_tip", "r_pinky_tip",
        "l_shoulder", "l_elbow", "l_wrist",
        "l_thumb_tip", "l_index_tip", "l_mid_tip", "l_ring_tip", "l_pinky_tip",
        "r_knee", "r_ankle", "r_toe", "l_knee", "l_ankle", "l_toe"
    });
    topBar->addWidget(m_addJointCombo);

    auto* placeBtn = new QPushButton("Click-to-Place", this);
    placeBtn->setCursor(Qt::PointingHandCursor);
    topBar->addWidget(placeBtn);

    auto* resetBtn = new QPushButton("Reset 2D", this);
    resetBtn->setCursor(Qt::PointingHandCursor);
    topBar->addWidget(resetBtn);

    m_throughLinesCheck = new QCheckBox("Through-lines", this);
    m_throughLinesCheck->setChecked(true);
    m_throughLinesCheck->setStyleSheet("color: #dbe4ef;");
    topBar->addWidget(m_throughLinesCheck);

    m_labelsCheck = new QCheckBox("Labels", this);
    m_labelsCheck->setChecked(true);
    m_labelsCheck->setStyleSheet("color: #dbe4ef;");
    m_labelsCheck->setToolTip("Show all joint labels (semi-transparent). Uncheck to show only the hovered/dragged label.");
    topBar->addWidget(m_labelsCheck);

    auto* zoomOutBtn = new QPushButton("-", this);
    zoomOutBtn->setFixedWidth(26);
    zoomOutBtn->setToolTip("Zoom out (or scroll wheel down)");
    topBar->addWidget(zoomOutBtn);

    auto* zoomLbl = new QLabel("100%", this);
    zoomLbl->setStyleSheet("color: #9fb0c3; font-size: 11px; min-width: 36px;");
    zoomLbl->setAlignment(Qt::AlignCenter);
    topBar->addWidget(zoomLbl);

    auto* zoomInBtn = new QPushButton("+", this);
    zoomInBtn->setFixedWidth(26);
    zoomInBtn->setToolTip("Zoom in (or scroll wheel up; right-drag empty space to pan)");
    topBar->addWidget(zoomInBtn);

    auto* zoomResetBtn = new QPushButton("1:1", this);
    zoomResetBtn->setToolTip("Reset zoom and pan");
    topBar->addWidget(zoomResetBtn);
    root->addLayout(topBar);

    const QImage sketchImg(m_sketchPath);
    const QImage modelImg(m_modelPreviewPath);
    const bool hasModelPreview = !modelImg.isNull();

    auto* splitRow = new QHBoxLayout();
    splitRow->setSpacing(8);
    m_canvas = new KeypointCanvasWidget(sketchImg, m_initialMap, this);
    splitRow->addWidget(m_canvas, 1);

    auto* previewPane = new QWidget(this);
    auto* previewCol = new QVBoxLayout(previewPane);
    previewCol->setContentsMargins(0, 0, 0, 0);
    previewCol->setSpacing(4);

    auto* previewHdrRow = new QHBoxLayout();
    previewHdrRow->setSpacing(6);
    auto* previewTitle = new QLabel("3D Pose View (drag any orange dot to fine-tune joints or tilt hands):", previewPane);
    previewTitle->setStyleSheet("color: #9fb0c3; font-size: 11px; font-weight: 600;");
    previewHdrRow->addWidget(previewTitle, 1);
    m_camReadoutLabel = new QLabel("Cam: --", previewPane);
    m_camReadoutLabel->setStyleSheet("color: #93c5fd; font-size: 10.5px; font-weight: 600;");
    previewHdrRow->addWidget(m_camReadoutLabel);
    previewCol->addLayout(previewHdrRow);

    auto* camBar = new QHBoxLayout();
    camBar->setSpacing(4);
    auto makeCamBtn = [&](const QString& text, const QString& tip, const QJsonObject& nav, const QString& msg) {
        auto* b = new QPushButton(text, previewPane);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(tip);
        b->setStyleSheet("padding: 2px 6px; font-size: 11px;");
        connect(b, &QPushButton::clicked, this, [this, nav, msg]() {
            nudgeCamera(nav, msg);
        });
        camBar->addWidget(b);
        return b;
    };
    makeCamBtn("◀ Yaw", "Rotate camera 5° left around character", QJsonObject{{"orbit_yaw_deg", -5.0}}, "Rotated camera 5° left");
    makeCamBtn("Yaw ▶", "Rotate camera 5° right around character", QJsonObject{{"orbit_yaw_deg", 5.0}}, "Rotated camera 5° right");
    makeCamBtn("▲ Higher", "Raise camera tilt angle +5° (higher angle looking down)", QJsonObject{{"orbit_pitch_deg", 5.0}}, "Raised camera tilt +5°");
    makeCamBtn("▼ Lower", "Lower camera tilt angle -5° (lower angle)", QJsonObject{{"orbit_pitch_deg", -5.0}}, "Lowered camera tilt -5°");
    makeCamBtn("Model ▲", "Raise character higher toward center of frame", QJsonObject{{"pan_up_cm", -6.0}}, "Raised character in view");
    makeCamBtn("Model ▼", "Lower character in frame", QJsonObject{{"pan_up_cm", 6.0}}, "Lowered character in view");
    makeCamBtn("Zoom +", "Move camera closer", QJsonObject{{"dolly_cm", 12.0}}, "Zoomed camera closer");
    makeCamBtn("Zoom -", "Move camera back", QJsonObject{{"dolly_cm", -12.0}}, "Zoomed camera back");
    makeCamBtn("Center", "Center camera target on the character (keeps yaw, tilt, and zoom)", QJsonObject{{"focus_center", true}}, "Centered camera target on character");

    m_lockCameraCheck = new QCheckBox("Lock Cam", previewPane);
    m_lockCameraCheck->setStyleSheet("color: #dbe4ef; font-size: 11px;");
    m_lockCameraCheck->setToolTip("Keep this exact camera angle & framing when clicking 'Apply Modified 2D Keypoints to 3D Pose'");
    connect(m_lockCameraCheck, &QCheckBox::toggled, this, [this](bool) {
        updateActionButtonStates();
    });
    camBar->addWidget(m_lockCameraCheck);
    camBar->addStretch(1);
    previewCol->addLayout(camBar);

    m_modelCanvas = new ModelPreviewWidget(modelImg, m_initialMap, m_actualMap, previewPane);
    previewCol->addWidget(m_modelCanvas, 1);
    splitRow->addWidget(previewPane, 1);
    root->addLayout(splitRow, 1);

    updateCameraReadout(poseDoc.value("camera").toObject());

    connect(m_modelCanvas, &ModelPreviewWidget::statusChanged, this, [this](const QString& t) {
        if (m_statusLabel)
        {
            m_statusLabel->setStyleSheet("color: #93c5fd; font-size: 11px;");
            m_statusLabel->setText(t);
        }
    });
    connect(m_modelCanvas, &ModelPreviewWidget::jointDragged, this, &KeypointEditorDialog::onModelJointDragged);
    connect(m_canvas, &KeypointCanvasWidget::statusChanged, this, [this](const QString& t) {
        if (m_statusLabel && !m_dirty2D)
        {
            m_statusLabel->setStyleSheet("color: #93c5fd; font-size: 11px;");
            m_statusLabel->setText(t);
        }
    });
    connect(m_canvas, &KeypointCanvasWidget::keypointsModified, this, [this]() {
        mark2DDirty("2D keypoints modified — click 'Apply Modified 2D Keypoints to 3D Pose' to update the 3D model.");
    });
    connect(m_throughLinesCheck, &QCheckBox::toggled, m_canvas, &KeypointCanvasWidget::setShowThroughLines);
    connect(m_labelsCheck, &QCheckBox::toggled, m_canvas, &KeypointCanvasWidget::setShowLabels);
    connect(zoomOutBtn, &QPushButton::clicked, this, [this]() { m_canvas->setZoom(m_canvas->zoom() / 1.25); });
    connect(zoomInBtn, &QPushButton::clicked, this, [this]() { m_canvas->setZoom(m_canvas->zoom() * 1.25); });
    connect(zoomResetBtn, &QPushButton::clicked, m_canvas, &KeypointCanvasWidget::resetView);
    connect(m_canvas, &KeypointCanvasWidget::zoomChanged, this, [zoomLbl](double z) {
        zoomLbl->setText(QString("%1%").arg(qRound(z * 100.0)));
    });

    // Single clean bottom bar with Framing + optional collapsible Pose Cues & Angles drawer
    const QJsonObject depthHints = poseDoc.value("depth_hints").toObject();
    const QJsonObject rArm = depthHints.value("right_arm").toObject();
    const QJsonObject lArm = depthHints.value("left_arm").toObject();
    const QJsonObject rLeg = depthHints.value("right_leg").toObject();
    const QJsonObject lLeg = depthHints.value("left_leg").toObject();
    const QJsonObject poseIntent = poseDoc.value("pose_intent").toObject();

    auto makeDepthCombo = [&](QHBoxLayout* row, QWidget* parentW, const QString& label, const QJsonObject& obj, const char* key) -> QComboBox* {
        auto* lbl = new QLabel(label, parentW);
        lbl->setStyleSheet("color: #9fb0c3; font-size: 11px;");
        row->addWidget(lbl);
        auto* cb = new QComboBox(parentW);
        cb->addItems({"Auto", "Toward Cam", "Away"});
        if (obj.contains(key))
        {
            cb->setCurrentIndex(obj.value(key).toBool() ? 1 : 2);
        }
        connect(cb, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            mark2DDirty("3D depth cues modified — click 'Apply Modified 2D Keypoints to 3D Pose' to update.");
        });
        row->addWidget(cb);
        return cb;
    };

    auto* quickRow = new QHBoxLayout();
    quickRow->setSpacing(6);
    auto* framingLbl = new QLabel("Framing:", this);
    framingLbl->setStyleSheet("color: #dbe4ef; font-weight: 600; font-size: 11px;");
    quickRow->addWidget(framingLbl);
    m_framingCombo = new QComboBox(this);
    m_framingCombo->addItems({"Auto", "Bust", "Upper Body", "Full Body"});
    const QString initFraming = poseDoc.value("framing").toString().trimmed().toLower();
    if (initFraming == "bust")
    {
        m_framingCombo->setCurrentIndex(1);
    }
    else if (initFraming == "upper_body")
    {
        m_framingCombo->setCurrentIndex(2);
    }
    else if (initFraming == "full_body")
    {
        m_framingCombo->setCurrentIndex(3);
    }
    connect(m_framingCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        mark2DDirty("Framing modified — click 'Apply Modified 2D Keypoints to 3D Pose' to update.");
    });
    quickRow->addWidget(m_framingCombo);

    m_rElbowDepth = makeDepthCombo(quickRow, this, "R Elbow:", rArm, "elbow_toward_camera");
    m_rHandDepth = makeDepthCombo(quickRow, this, "R Hand:", rArm, "hand_toward_camera");
    m_rPalmDepth = makeDepthCombo(quickRow, this, "R Palm:", rArm, "palm_toward_camera");
    m_lElbowDepth = makeDepthCombo(quickRow, this, "L Elbow:", lArm, "elbow_toward_camera");
    m_lHandDepth = makeDepthCombo(quickRow, this, "L Hand:", lArm, "hand_toward_camera");
    m_lPalmDepth = makeDepthCombo(quickRow, this, "L Palm:", lArm, "palm_toward_camera");

    auto* advBtn = new QPushButton("Legs, Head & Angles...", this);
    advBtn->setCheckable(true);
    advBtn->setChecked(false);
    advBtn->setCursor(Qt::PointingHandCursor);
    quickRow->addWidget(advBtn);
    quickRow->addStretch(1);
    root->addLayout(quickRow);

    m_advancedRotPanel = new QWidget(this);
    m_advancedRotPanel->setVisible(false);
    auto* advLayout = new QVBoxLayout(m_advancedRotPanel);
    advLayout->setContentsMargins(0, 2, 0, 2);
    advLayout->setSpacing(5);

    auto makeFootCombo = [&](QHBoxLayout* row, const QString& label, const QJsonObject& legObj) -> QComboBox* {
        auto* lbl = new QLabel(label, m_advancedRotPanel);
        lbl->setStyleSheet("color: #9fb0c3; font-size: 11px;");
        row->addWidget(lbl);
        auto* cb = new QComboBox(m_advancedRotPanel);
        cb->addItems({"Auto", "Flat on Floor", "Pointed / Tiptoe"});
        if (legObj.contains("foot_flat"))
        {
            cb->setCurrentIndex(legObj.value("foot_flat").toBool() ? 1 : 2);
        }
        connect(cb, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            mark2DDirty("Foot stance cue modified — click 'Apply Modified 2D Keypoints to 3D Pose' to update.");
        });
        row->addWidget(cb);
        return cb;
    };

    auto* depthRow2 = new QHBoxLayout();
    depthRow2->setSpacing(6);
    auto* cueTitle2 = new QLabel("Legs & Head Cues:", m_advancedRotPanel);
    cueTitle2->setStyleSheet("color: #dbe4ef; font-weight: 600; font-size: 11px;");
    depthRow2->addWidget(cueTitle2);
    m_rKneeDepth = makeDepthCombo(depthRow2, m_advancedRotPanel, "R Knee:", rLeg, "knee_toward_camera");
    m_rFootMode = makeFootCombo(depthRow2, "R Foot:", rLeg);
    m_lKneeDepth = makeDepthCombo(depthRow2, m_advancedRotPanel, "L Knee:", lLeg, "knee_toward_camera");
    m_lFootMode = makeFootCombo(depthRow2, "L Foot:", lLeg);

    auto* faceLbl = new QLabel("Head:", m_advancedRotPanel);
    faceLbl->setStyleSheet("color: #9fb0c3; font-size: 11px;");
    depthRow2->addWidget(faceLbl);
    m_headFacingCombo = new QComboBox(m_advancedRotPanel);
    m_headFacingCombo->addItems({"Auto", "Profile Left", "3/4 Left", "Front", "3/4 Right", "Profile Right"});
    const QString initHeadFacing = poseIntent.value("head_facing_on_screen").toString().trimmed().toLower();
    if (initHeadFacing == "profile_viewer_left")
    {
        m_headFacingCombo->setCurrentIndex(1);
    }
    else if (initHeadFacing == "three_quarter_viewer_left" || initHeadFacing == "viewer_left")
    {
        m_headFacingCombo->setCurrentIndex(2);
    }
    else if (initHeadFacing == "front")
    {
        m_headFacingCombo->setCurrentIndex(3);
    }
    else if (initHeadFacing == "three_quarter_viewer_right" || initHeadFacing == "viewer_right")
    {
        m_headFacingCombo->setCurrentIndex(4);
    }
    else if (initHeadFacing == "profile_viewer_right")
    {
        m_headFacingCombo->setCurrentIndex(5);
    }
    else if (poseIntent.contains("head_yaw_on_screen_deg"))
    {
        const double yawScreen = poseIntent.value("head_yaw_on_screen_deg").toDouble(0.0);
        if (yawScreen <= -60.0)
        {
            m_headFacingCombo->setCurrentIndex(1);
        }
        else if (yawScreen < -15.0)
        {
            m_headFacingCombo->setCurrentIndex(2);
        }
        else if (yawScreen <= 15.0)
        {
            m_headFacingCombo->setCurrentIndex(3);
        }
        else if (yawScreen < 60.0)
        {
            m_headFacingCombo->setCurrentIndex(4);
        }
        else
        {
            m_headFacingCombo->setCurrentIndex(5);
        }
    }
    connect(m_headFacingCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        mark2DDirty("2D head facing direction modified — click 'Apply Modified 2D Keypoints to 3D Pose' to update.");
    });
    depthRow2->addWidget(m_headFacingCombo);

    m_headLookCombo = new QComboBox(m_advancedRotPanel);
    m_headLookCombo->addItems({"Look: Auto", "Looking Up", "Level", "Looking Down"});
    const QString initHeadPitchStr = poseIntent.value("head_pitch").toString().trimmed().toLower();
    if (poseIntent.contains("head_pitch_deg"))
    {
        const double hpDeg = poseIntent.value("head_pitch_deg").toDouble(0.0);
        if (hpDeg > 4.0)
        {
            m_headLookCombo->setCurrentIndex(1);
        }
        else if (hpDeg < -4.0)
        {
            m_headLookCombo->setCurrentIndex(3);
        }
        else
        {
            m_headLookCombo->setCurrentIndex(2);
        }
    }
    else if (initHeadPitchStr == "looking_up" || initHeadPitchStr == "chin_up")
    {
        m_headLookCombo->setCurrentIndex(1);
    }
    else if (initHeadPitchStr == "looking_down" || initHeadPitchStr == "chin_down")
    {
        m_headLookCombo->setCurrentIndex(3);
    }
    else if (initHeadPitchStr == "neutral" || initHeadPitchStr == "level")
    {
        m_headLookCombo->setCurrentIndex(2);
    }
    connect(m_headLookCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        mark2DDirty("2D head look angle modified — click 'Apply Modified 2D Keypoints to 3D Pose' to update.");
    });
    depthRow2->addWidget(m_headLookCombo);

    m_headLeanCombo = new QComboBox(m_advancedRotPanel);
    m_headLeanCombo->addItems({"Lean: Auto", "Lean Left ⟲", "Upright", "Lean Right ⟳"});
    if (poseIntent.contains("head_tilt_on_screen_deg"))
    {
        const double htDeg = poseIntent.value("head_tilt_on_screen_deg").toDouble(0.0);
        if (htDeg > 4.0)
        {
            m_headLeanCombo->setCurrentIndex(1);
        }
        else if (htDeg < -4.0)
        {
            m_headLeanCombo->setCurrentIndex(3);
        }
        else
        {
            m_headLeanCombo->setCurrentIndex(2);
        }
    }
    connect(m_headLeanCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        mark2DDirty("2D head lean modified — click 'Apply Modified 2D Keypoints to 3D Pose' to update.");
    });
    depthRow2->addWidget(m_headLeanCombo);
    depthRow2->addStretch(1);
    advLayout->addLayout(depthRow2);

    m_rotTable = new QTableWidget(0, 5, m_advancedRotPanel);
    m_rotTable->setHorizontalHeaderLabels({"Bone", "X", "Y", "Z", "What the values do"});
    m_rotTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_rotTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    m_rotTable->verticalHeader()->setVisible(false);
    m_rotTable->setMaximumHeight(160);
    m_rotTable->setStyleSheet("QTableWidget { background: #121821; color: #e6edf3; gridline-color: #263040; }"
                              "QHeaderView::section { background: #141a23; color: #dbe4ef; }");
    populateRotationTable(poseDoc.value("rotations").toObject());
    advLayout->addWidget(m_rotTable);

    auto* addRow = new QHBoxLayout();
    auto* boneCombo = new QComboBox(m_advancedRotPanel);
    boneCombo->addItems({
        "hip", "pelvis", "spine1", "spine2", "spine3", "spine4", "neck1", "neck2", "head",
        "l_shoulder", "l_upperarm", "l_forearm", "l_hand", "r_shoulder", "r_upperarm", "r_forearm", "r_hand",
        "l_thigh", "l_shin", "l_foot", "r_thigh", "r_shin", "r_foot"
    });
    auto* addBoneBtn = new QPushButton("Add bone row", m_advancedRotPanel);
    addRow->addWidget(boneCombo);
    addRow->addWidget(addBoneBtn);
    addRow->addStretch(1);
    advLayout->addLayout(addRow);
    root->addWidget(m_advancedRotPanel);

    connect(advBtn, &QPushButton::toggled, m_advancedRotPanel, &QWidget::setVisible);
    connect(addBoneBtn, &QPushButton::clicked, this, [this, boneCombo]() {
        const QString bone = boneCombo->currentText();
        for (int r = 0; r < m_rotTable->rowCount(); ++r)
        {
            if (m_rotTable->item(r, 0) && m_rotTable->item(r, 0)->text() == bone)
            {
                return;
            }
        }
        addRotationRow(bone, 0.0, 0.0, 0.0);
    });

    m_dirty2D = !hasModelPreview;

    m_statusLabel = new QLabel(
        hasModelPreview
            ? "Drag green dots on the left if needed, drag orange dots on the right for fine 3D tweaks (dragging a fingertip tilts the hand), then click 'Accept and Set Pose'."
            : "Click 'Apply Modified 2D Keypoints to 3D Pose' to solve and inspect the 3D model.",
        this
    );
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setStyleSheet(hasModelPreview ? "color: #93c5fd; font-size: 11px;" : "color: #fbbf24; font-size: 11px;");
    root->addWidget(m_statusLabel);

    connect(placeBtn, &QPushButton::clicked, this, [this]() {
        if (m_addJointCombo->currentIndex() > 0)
        {
            m_canvas->setPendingAddJoint(m_addJointCombo->currentText());
        }
    });
    connect(resetBtn, &QPushButton::clicked, this, [this]() {
        m_canvas->setKeypoints(m_initialMap);
        mark2DDirty("Reset 2D keypoints — click 'Apply Modified 2D Keypoints to 3D Pose' to update the 3D model.");
    });

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto* cancelBtn = new QPushButton("Cancel", this);
    cancelBtn->setCursor(Qt::PointingHandCursor);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btnRow->addWidget(cancelBtn);

    m_apply2DBtn = new QPushButton("Apply Modified 2D Keypoints to 3D Pose", this);
    m_apply2DBtn->setCursor(Qt::PointingHandCursor);
    connect(m_apply2DBtn, &QPushButton::clicked, this, &KeypointEditorDialog::onApplyModified2DKeypoints);
    btnRow->addWidget(m_apply2DBtn);

    m_acceptBtn = new QPushButton("Accept and Set Pose", this);
    m_acceptBtn->setCursor(Qt::PointingHandCursor);
    connect(m_acceptBtn, &QPushButton::clicked, this, &KeypointEditorDialog::onAcceptAndSetPose);
    btnRow->addWidget(m_acceptBtn);
    root->addLayout(btnRow);

    updateActionButtonStates();
}

void KeypointEditorDialog::populateRotationTable(const QJsonObject& rotations)
{
    m_initialRotations.clear();
    m_allInitialRotations.clear();
    if (m_rotTable)
    {
        m_rotTable->setRowCount(0);
    }
    QStringList bones = rotations.keys();
    bones.sort();
    for (const QString& bone : bones)
    {
        const QJsonObject r = rotations.value(bone).toObject();
        m_allInitialRotations[bone] = QVector<double>{
            r.value("x").toDouble(),
            r.value("y").toDouble(),
            r.value("z").toDouble()
        };
        static const QStringList skip{"thumb", "index", "mid", "ring", "pinky", "toe"};
        bool isFine = false;
        for (const QString& s : skip)
        {
            if (bone.contains(s))
            {
                isFine = true;
                break;
            }
        }
        if (isFine)
        {
            continue;
        }
        addRotationRow(bone, r.value("x").toDouble(), r.value("y").toDouble(), r.value("z").toDouble());
    }
}

void KeypointEditorDialog::addRotationRow(const QString& bone, double x, double y, double z)
{
    const int row = m_rotTable->rowCount();
    m_rotTable->insertRow(row);
    auto* nameItem = new QTableWidgetItem(bone);
    nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
    m_rotTable->setItem(row, 0, nameItem);
    auto* hintItem = new QTableWidgetItem(rotationHint(bone));
    hintItem->setFlags(hintItem->flags() & ~Qt::ItemIsEditable);
    hintItem->setToolTip(rotationHint(bone));
    m_rotTable->setItem(row, 4, hintItem);
    const double vals[3] = {x, y, z};
    for (int c = 0; c < 3; ++c)
    {
        auto* spin = new QDoubleSpinBox(m_rotTable);
        spin->setRange(-180.0, 180.0);
        spin->setDecimals(1);
        spin->setSingleStep(1.0);
        spin->setValue(vals[c]);
        m_rotTable->setCellWidget(row, c + 1, spin);
    }
    m_initialRotations[bone] = QVector<double>{x, y, z};
}

QJsonObject KeypointEditorDialog::changedTableRotationsJson() const
{
    QJsonObject out;
    if (!m_rotTable)
    {
        return out;
    }
    for (int r = 0; r < m_rotTable->rowCount(); ++r)
    {
        if (!m_rotTable->item(r, 0))
        {
            continue;
        }
        const QString bone = m_rotTable->item(r, 0)->text();
        double v[3] = {0.0, 0.0, 0.0};
        for (int c = 0; c < 3; ++c)
        {
            if (auto* spin = qobject_cast<QDoubleSpinBox*>(m_rotTable->cellWidget(r, c + 1)))
            {
                v[c] = spin->value();
            }
        }
        const QVector<double> init = m_initialRotations.value(bone, QVector<double>{0.0, 0.0, 0.0});
        if (std::abs(v[0] - init[0]) > 0.05 || std::abs(v[1] - init[1]) > 0.05 || std::abs(v[2] - init[2]) > 0.05)
        {
            out[bone] = QJsonObject{{"x", v[0]}, {"y", v[1]}, {"z", v[2]}};
        }
    }
    return out;
}

QJsonObject KeypointEditorDialog::changedRotationsJson() const
{
    QJsonObject out = m_graphicalRotations;
    const QJsonObject tableChanges = changedTableRotationsJson();
    for (auto it = tableChanges.constBegin(); it != tableChanges.constEnd(); ++it)
    {
        out[it.key()] = it.value();
    }
    return out;
}

QJsonObject KeypointEditorDialog::correctedKeypointsJson() const
{
    QJsonObject out;
    const QMap<QString, QPointF> kps = m_canvas->keypoints();
    for (auto it = kps.begin(); it != kps.end(); ++it)
    {
        QJsonArray arr;
        arr.append(std::round(it.value().x() * 1000.0) / 1000.0);
        arr.append(std::round(it.value().y() * 1000.0) / 1000.0);
        out[it.key()] = arr;
    }
    return out;
}

QString KeypointEditorDialog::framingValue() const
{
    if (!m_framingCombo)
    {
        return QString();
    }
    switch (m_framingCombo->currentIndex())
    {
    case 1: return QStringLiteral("bust");
    case 2: return QStringLiteral("upper_body");
    case 3: return QStringLiteral("full_body");
    default: return QString();
    }
}

QJsonObject KeypointEditorDialog::depthHintsJson() const
{
    QJsonObject out;
    auto addBoolCue = [](QJsonObject& obj, const QString& key, QComboBox* cb) {
        if (cb && cb->currentIndex() != 0)
        {
            obj[key] = (cb->currentIndex() == 1);
        }
    };

    QJsonObject rArm;
    addBoolCue(rArm, QStringLiteral("elbow_toward_camera"), m_rElbowDepth);
    addBoolCue(rArm, QStringLiteral("hand_toward_camera"), m_rHandDepth);
    addBoolCue(rArm, QStringLiteral("palm_toward_camera"), m_rPalmDepth);
    if (!rArm.isEmpty())
    {
        out["right_arm"] = rArm;
    }

    QJsonObject lArm;
    addBoolCue(lArm, QStringLiteral("elbow_toward_camera"), m_lElbowDepth);
    addBoolCue(lArm, QStringLiteral("hand_toward_camera"), m_lHandDepth);
    addBoolCue(lArm, QStringLiteral("palm_toward_camera"), m_lPalmDepth);
    if (!lArm.isEmpty())
    {
        out["left_arm"] = lArm;
    }

    QJsonObject rLeg;
    addBoolCue(rLeg, QStringLiteral("knee_toward_camera"), m_rKneeDepth);
    if (m_rFootMode && m_rFootMode->currentIndex() != 0)
    {
        rLeg["foot_flat"] = (m_rFootMode->currentIndex() == 1);
    }
    if (!rLeg.isEmpty())
    {
        out["right_leg"] = rLeg;
    }

    QJsonObject lLeg;
    addBoolCue(lLeg, QStringLiteral("knee_toward_camera"), m_lKneeDepth);
    if (m_lFootMode && m_lFootMode->currentIndex() != 0)
    {
        lLeg["foot_flat"] = (m_lFootMode->currentIndex() == 1);
    }
    if (!lLeg.isEmpty())
    {
        out["left_leg"] = lLeg;
    }
    return out;
}

QJsonObject KeypointEditorDialog::poseIntentJson() const
{
    QJsonObject out = m_doc.value("pose_intent").toObject();

    if (m_headFacingCombo)
    {
        const int idx = m_headFacingCombo->currentIndex();
        out.remove("head_yaw_on_screen_deg");
        switch (idx)
        {
        case 1:
            out["head_facing_on_screen"] = QStringLiteral("profile_viewer_left");
            break;
        case 2:
            out["head_facing_on_screen"] = QStringLiteral("three_quarter_viewer_left");
            break;
        case 3:
            out["head_facing_on_screen"] = QStringLiteral("front");
            break;
        case 4:
            out["head_facing_on_screen"] = QStringLiteral("three_quarter_viewer_right");
            break;
        case 5:
            out["head_facing_on_screen"] = QStringLiteral("profile_viewer_right");
            break;
        default:
            out.remove("head_facing_on_screen");
            break;
        }
    }

    if (m_headLookCombo)
    {
        const int idx = m_headLookCombo->currentIndex();
        out.remove("head_pitch");
        switch (idx)
        {
        case 1:
            out["head_pitch_deg"] = 16.0;
            break;
        case 2:
            out["head_pitch_deg"] = 0.0;
            break;
        case 3:
            out["head_pitch_deg"] = -16.0;
            break;
        default:
            out.remove("head_pitch_deg");
            break;
        }
    }

    if (m_headLeanCombo)
    {
        const int idx = m_headLeanCombo->currentIndex();
        switch (idx)
        {
        case 1:
            out["head_tilt_on_screen_deg"] = 14.0;
            break;
        case 2:
            out["head_tilt_on_screen_deg"] = 0.0;
            break;
        case 3:
            out["head_tilt_on_screen_deg"] = -14.0;
            break;
        default:
            out.remove("head_tilt_on_screen_deg");
            break;
        }
    }

    return out;
}

void KeypointEditorDialog::mark2DDirty(const QString& reason)
{
    m_dirty2D = true;
    updateActionButtonStates();
    if (m_statusLabel && !reason.isEmpty())
    {
        m_statusLabel->setStyleSheet("color: #fbbf24; font-size: 11px; font-weight: 600;");
        m_statusLabel->setText(reason);
    }
}

void KeypointEditorDialog::updateActionButtonStates()
{
    if (!m_apply2DBtn || !m_acceptBtn)
    {
        return;
    }
    const bool allowApply = m_dirty2D || m_cameraAdjusted;
    if (m_dirty2D)
    {
        m_apply2DBtn->setEnabled(true);
        m_apply2DBtn->setStyleSheet(
            "background-color: #2563eb; color: #ffffff; border: 1px solid #3b82f6; "
            "border-radius: 4px; padding: 6px 14px; font-weight: 700;"
        );
        m_apply2DBtn->setToolTip("Re-solve the 3D pose from your updated 2D keypoints and cues.");

        m_acceptBtn->setEnabled(false);
        m_acceptBtn->setStyleSheet(
            "background-color: #1f2937; color: #6b7280; border: 1px solid #374151; "
            "border-radius: 4px; padding: 6px 14px; font-weight: 600;"
        );
        m_acceptBtn->setToolTip("Click 'Apply Modified 2D Keypoints to 3D Pose' first to apply your 2D edits.");
    }
    else
    {
        m_apply2DBtn->setEnabled(allowApply);
        m_apply2DBtn->setStyleSheet(
            allowApply
                ? "background-color: #1d4ed8; color: #e0e7ff; border: 1px solid #3b82f6; border-radius: 4px; padding: 6px 14px; font-weight: 600;"
                : "background-color: #1f2937; color: #6b7280; border: 1px solid #374151; border-radius: 4px; padding: 6px 14px; font-weight: 600;"
        );
        m_apply2DBtn->setToolTip(
            allowApply
                ? "Re-solve the 3D pose to fit your updated camera angle (or click 'Accept and Set Pose' to keep as-is)."
                : "2D keypoints already match the current 3D solve (move any green dot or cue to re-enable)."
        );

        m_acceptBtn->setEnabled(true);
        m_acceptBtn->setStyleSheet(
            "background-color: #059669; color: #ffffff; border: 1px solid #10b981; "
            "border-radius: 4px; padding: 6px 14px; font-weight: 700;"
        );
        m_acceptBtn->setToolTip("Accept this 3D pose and save it without launching another AI turn.");
    }
}

void KeypointEditorDialog::updateCameraReadout(const QJsonObject& camObj)
{
    if (!m_camReadoutLabel)
    {
        return;
    }
    if (camObj.isEmpty())
    {
        m_camReadoutLabel->setText("Cam: Active View");
        return;
    }
    const double yaw = camObj.contains("yaw_deg")
        ? camObj.value("yaw_deg").toDouble(0.0)
        : camObj.value("yawDeg").toDouble(0.0);
    const double pitch = camObj.contains("pitch_deg")
        ? camObj.value("pitch_deg").toDouble(0.0)
        : camObj.value("pitchDeg").toDouble(0.0);
    const double dist = camObj.contains("distance_cm")
        ? camObj.value("distance_cm").toDouble(0.0)
        : (camObj.contains("distanceCm")
            ? camObj.value("distanceCm").toDouble(0.0)
            : camObj.value("focalDistanceCm").toDouble(0.0));
    m_manualYawDeg = yaw;
    m_manualPitchDeg = pitch;
    m_camReadoutLabel->setText(
        QString("Cam: Yaw %1° | Tilt %2%3° | %4cm")
            .arg(qRound(yaw))
            .arg(pitch >= 0.0 ? "+" : "")
            .arg(qRound(pitch))
            .arg(qRound(dist))
    );
}

void KeypointEditorDialog::nudgeCamera(const QJsonObject& navParams, const QString& statusMsg)
{
    QJsonObject req = navParams;
    const QString fig = m_doc.value("figure").toString();
    if (!fig.isEmpty())
    {
        req["figure_name"] = fig;
    }
    const QJsonObject camRes = DazBridgeService::instance().executeCommand(QStringLiteral("navigate_camera"), req);
    if (!camRes.value("ok").toBool(false))
    {
        if (m_statusLabel)
        {
            m_statusLabel->setStyleSheet("color: #f87171; font-size: 11px;");
            m_statusLabel->setText(QString("Camera adjust failed: %1").arg(camRes.value("error").toString()));
        }
        return;
    }
    m_cameraAdjusted = true;
    updateCameraReadout(camRes);
    refresh3DPreviewFromLiveScene();
    updateActionButtonStates();
    if (m_statusLabel && !m_dirty2D)
    {
        m_statusLabel->setStyleSheet("color: #93c5fd; font-size: 11px;");
        m_statusLabel->setText(
            QString("%1 (Yaw %2°, Tilt %3°). Projected 3D keypoints synced.")
                .arg(statusMsg)
                .arg(qRound(m_manualYawDeg))
                .arg(qRound(m_manualPitchDeg))
        );
    }
}

void KeypointEditorDialog::refresh3DPreviewFromLiveScene()
{
    if (m_modelPreviewPath.isEmpty())
    {
        m_modelPreviewPath = QDir::tempPath() + QStringLiteral("/sketch2pose_review_model.png");
    }
    if (!m_modelCanvas)
    {
        return;
    }

    DazBridgeService::instance().executeCommand(
        QStringLiteral("set_sketch_frame"),
        QJsonObject{{"sketch_path", m_sketchPath}}
    );
    DazBridgeService::instance().executeCommand(
        QStringLiteral("render_viewport_preview"),
        QJsonObject{{"output_path", m_modelPreviewPath}}
    );
    QImage newImg(m_modelPreviewPath);

    QJsonArray names;
    const QMap<QString, QPointF> targetMap = m_canvas->keypoints();
    for (auto it = targetMap.constBegin(); it != targetMap.constEnd(); ++it)
    {
        names.append(it.key());
    }
    for (auto it = m_actualMap.constBegin(); it != m_actualMap.constEnd(); ++it)
    {
        if (!targetMap.contains(it.key()))
        {
            names.append(it.key());
        }
    }
    if (names.isEmpty())
    {
        names.append(QStringLiteral("hip"));
    }

    const QJsonObject lmResp = DazBridgeService::instance().executeCommand(
        QStringLiteral("get_landmark_positions"),
        QJsonObject{{"names", names}}
    );
    const QJsonObject uvRect = lmResp.value("uvRect").toObject();
    if (!newImg.isNull() && uvRect.value("w").toDouble() > 0.05 && uvRect.value("h").toDouble() > 0.05)
    {
        const int cw = newImg.width();
        const int ch = newImg.height();
        newImg = newImg.copy(QRect(
            qRound(uvRect.value("x").toDouble() * cw),
            qRound(uvRect.value("y").toDouble() * ch),
            qRound(uvRect.value("w").toDouble() * cw),
            qRound(uvRect.value("h").toDouble() * ch)
        ).intersected(newImg.rect()));
        newImg.save(m_modelPreviewPath);
    }

    QMap<QString, QPointF> refreshedActuals;
    const QJsonObject landmarks = lmResp.value("landmarks").toObject();
    for (auto it = landmarks.constBegin(); it != landmarks.constEnd(); ++it)
    {
        const QJsonArray arr = it.value().toObject().value("screenPos").toArray();
        if (arr.size() >= 2)
        {
            refreshedActuals[it.key()] = QPointF(arr[0].toDouble(), arr[1].toDouble());
        }
    }
    m_actualMap = refreshedActuals;
    m_modelCanvas->updateSnapshot(newImg, targetMap, m_actualMap);
}

void KeypointEditorDialog::onApplyModified2DKeypoints()
{
    QJsonObject req{
        {"sketch_path", m_sketchPath},
        {"keypoints", correctedKeypointsJson()},
        {"depth_hints", depthHintsJson()},
        {"user_rotations", changedTableRotationsJson()},
        {"save_as", "last"},
        {"rounds", 2}
    };
    if (!m_docPath.isEmpty())
    {
        req["document_path"] = m_docPath;
    }
    const QString fr = framingValue();
    if (!fr.isEmpty())
    {
        req["framing"] = fr;
    }
    const QString fig = m_doc.value("figure").toString();
    if (!fig.isEmpty())
    {
        req["figure_name"] = fig;
    }
    if (m_doc.contains("visibility"))
    {
        req["visibility"] = m_doc.value("visibility");
    }
    const QJsonObject nextIntent = poseIntentJson();
    if (!nextIntent.isEmpty())
    {
        req["pose_intent"] = nextIntent;
    }
    if (m_lockCameraCheck && m_lockCameraCheck->isChecked())
    {
        req["freeze_camera"] = true;
    }
    else if (m_cameraAdjusted)
    {
        req["yaw_deg"] = m_manualYawDeg;
        req["pitch_deg"] = m_manualPitchDeg;
    }
    else
    {
        // Re-estimate camera cleanly from the updated 2D keypoints rather than sticking to old camera_initial.
        req["reestimate_camera"] = true;
    }

    if (m_statusLabel)
    {
        m_statusLabel->setStyleSheet("color: #60a5fa; font-size: 11px; font-weight: 600;");
        m_statusLabel->setText("Solving 3D pose from your 2D keypoints...");
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QApplication::processEvents();
    const QJsonObject out = DazBridgeService::instance().executeCommand(QStringLiteral("solve_pose"), req);
    QApplication::restoreOverrideCursor();

    if (!out.value("ok").toBool(false))
    {
        if (m_statusLabel)
        {
            m_statusLabel->setStyleSheet("color: #f87171; font-size: 11px; font-weight: 600;");
            m_statusLabel->setText(QString("3D solve failed: %1").arg(out.value("error").toString()));
        }
        return;
    }

    const QJsonObject newDoc = out.value("pose_document").toObject();
    if (!newDoc.isEmpty())
    {
        m_doc = newDoc;
        m_canvas->setKeypoints(jsonToKeypointMap(newDoc.value("keypoints").toObject()));
        populateRotationTable(newDoc.value("rotations").toObject());
    }
    const QString savedTo = out.value("document_saved_to").toString();
    if (!savedTo.isEmpty())
    {
        m_docPath = savedTo;
    }
    m_graphicalRotations = QJsonObject();
    refresh3DPreviewFromLiveScene();
    updateCameraReadout(out.value("camera").toObject());

    m_dirty2D = false;
    m_cameraAdjusted = false;
    updateActionButtonStates();
    if (m_statusLabel)
    {
        m_statusLabel->setStyleSheet("color: #34d399; font-size: 11px; font-weight: 600;");
        m_statusLabel->setText(
            QString("3D pose updated (mean err %1, worst %2). Inspect 3D view, drag orange dots to fine-tune, or click 'Accept and Set Pose'.")
                .arg(out.value("meanErr").toDouble(), 0, 'f', 3)
                .arg(out.value("worstErr").toDouble(), 0, 'f', 3)
        );
    }
}

void KeypointEditorDialog::onAcceptAndSetPose()
{
    const QJsonObject tablePatch = changedTableRotationsJson();
    if (!tablePatch.isEmpty())
    {
        DazBridgeService::instance().executeCommand(
            QStringLiteral("apply_pose"),
            QJsonObject{
                {"figure_name", m_doc.value("figure").toString()},
                {"bone_rotations", tablePatch},
                {"reset_first", false}
            }
        );
    }
    const QJsonObject capOut = DazBridgeService::instance().executeCommand(
        QStringLiteral("capture_pose_document"),
        QJsonObject{
            {"save_as", QStringLiteral("reviewed")},
            {"figure_name", m_doc.value("figure").toString()}
        }
    );
    if (capOut.value("ok").toBool(false))
    {
        const QString savedTo = capOut.value("document_saved_to").toString();
        if (!savedTo.isEmpty())
        {
            m_docPath = savedTo;
        }
        const QJsonObject capDoc = capOut.value("pose_document").toObject();
        if (!capDoc.isEmpty())
        {
            m_doc = capDoc;
        }
    }
    accept();
}

void KeypointEditorDialog::onModelJointDragged(const QString& jointName, const QPointF& newUv)
{
    const QPointF oldUv = m_actualMap.value(jointName, newUv);
    m_actualMap[jointName] = newUv;

    auto uvArr = [](const QPointF& pt) -> QJsonArray {
        return QJsonArray{pt.x(), pt.y()};
    };

    const QJsonObject hints = depthHintsJson();
    QString limb;
    QString prefix;
    bool isArm = false;
    if (jointName == "r_elbow" || jointName == "r_wrist")
    {
        limb = QStringLiteral("right_arm");
        prefix = QStringLiteral("r");
        isArm = true;
    }
    else if (jointName == "l_elbow" || jointName == "l_wrist")
    {
        limb = QStringLiteral("left_arm");
        prefix = QStringLiteral("l");
        isArm = true;
    }
    else if (jointName == "r_knee" || jointName == "r_ankle")
    {
        limb = QStringLiteral("right_leg");
        prefix = QStringLiteral("r");
    }
    else if (jointName == "l_knee" || jointName == "l_ankle")
    {
        limb = QStringLiteral("left_leg");
        prefix = QStringLiteral("l");
    }

    if (!limb.isEmpty())
    {
        const QString endKey = prefix + (isArm ? "_wrist" : "_ankle");
        const QString midKey = prefix + (isArm ? "_elbow" : "_knee");
        const QPointF endPt = m_actualMap.value(endKey, newUv);
        QJsonObject ik{
            {"figure_name", m_doc.value("figure").toString()},
            {"limb", limb},
            {"screen_uv", uvArr(endPt)}
        };
        if (m_actualMap.contains(midKey))
        {
            ik[isArm ? "elbow_screen_uv" : "knee_screen_uv"] = uvArr(m_actualMap.value(midKey));
        }
        if (isArm)
        {
            // Keep existing hand & fingertip orientation steady when repositioning the wrist/elbow.
            const QPointF dragShift = (jointName == endKey) ? (newUv - oldUv) : QPointF(0.0, 0.0);
            QJsonObject tipsObj;
            for (const char* dn : {"thumb", "index", "mid", "ring", "pinky"})
            {
                const QString tipKey = prefix + QStringLiteral("_") + QString::fromLatin1(dn) + QStringLiteral("_tip");
                if (m_actualMap.contains(tipKey))
                {
                    const QPointF shifted = m_actualMap.value(tipKey) + dragShift;
                    tipsObj[QString::fromLatin1(dn)] = QJsonArray{
                        std::clamp(shifted.x(), 0.0, 1.0),
                        std::clamp(shifted.y(), 0.0, 1.0)
                    };
                }
            }
            if (!tipsObj.isEmpty())
            {
                ik["finger_tips_screen_uv"] = tipsObj;
            }
        }
        else
        {
            const QString toeKey = prefix + QStringLiteral("_toe");
            if (m_actualMap.contains(toeKey))
            {
                const QPointF dragShift = (jointName == endKey) ? (newUv - oldUv) : QPointF(0.0, 0.0);
                const QPointF shifted = m_actualMap.value(toeKey) + dragShift;
                ik["toe_screen_uv"] = QJsonArray{
                    std::clamp(shifted.x(), 0.0, 1.0),
                    std::clamp(shifted.y(), 0.0, 1.0)
                };
            }
        }
        const QJsonObject limbHints = hints.value(limb).toObject();
        for (auto it = limbHints.constBegin(); it != limbHints.constEnd(); ++it)
        {
            ik[it.key()] = it.value();
        }
        const QJsonObject ikRes = DazBridgeService::instance().executeCommand(QStringLiteral("pose_limb_ik"), ik);
        const QJsonObject applied = ikRes.value("applied").toObject();
        for (auto it = applied.constBegin(); it != applied.constEnd(); ++it)
        {
            m_graphicalRotations[it.key()] = it.value();
        }
    }
    else
    {
        // Fingertips, head/face, shoulders, chest, and hips use direct 3D screen-space coordinate optimization
        // so dragging any orange dot moves the real 3D anatomy accurately (including tilting hands toward/away from face).
        QJsonObject anchors;
        if (jointName == "head_top" && m_actualMap.contains("chin"))
        {
            anchors["chin"] = uvArr(m_actualMap.value("chin"));
        }
        else if ((jointName == "chest" || jointName == "neck_base") && m_actualMap.contains("hip"))
        {
            anchors["hip"] = uvArr(m_actualMap.value("hip"));
        }
        const QJsonObject nudgeRes = DazBridgeService::instance().executeCommand(
            QStringLiteral("nudge_landmark_3d"),
            QJsonObject{
                {"figure_name", m_doc.value("figure").toString()},
                {"landmark", jointName},
                {"screen_uv", uvArr(newUv)},
                {"anchors", anchors}
            }
        );
        const QJsonObject applied = nudgeRes.value("applied").toObject();
        for (auto it = applied.constBegin(); it != applied.constEnd(); ++it)
        {
            m_graphicalRotations[it.key()] = it.value();
        }
    }

    refresh3DPreviewFromLiveScene();
    if (m_statusLabel && !m_dirty2D)
    {
        m_statusLabel->setStyleSheet("color: #34d399; font-size: 11px;");
        m_statusLabel->setText(QString("Updated 3D '%1'. Drag another orange dot or click 'Accept and Set Pose'.").arg(jointName));
    }
}

namespace {

bool g_poseEditorOpen = false;

struct EditorOpenGuard
{
    EditorOpenGuard() { g_poseEditorOpen = true; }
    ~EditorOpenGuard() { g_poseEditorOpen = false; }
};

} // namespace

bool KeypointEditorDialog::isEditorOpen()
{
    return g_poseEditorOpen;
}

bool KeypointEditorDialog::openDocumentModal(
    const QString& docPath,
    QWidget* parent,
    QString* outFinalDocPath,
    QJsonObject* outFinalDoc,
    QString* outError)
{
    if (g_poseEditorOpen)
    {
        if (outError)
        {
            *outError = QStringLiteral("Pose Editor is already open.");
        }
        return false;
    }

    QFile docFile(docPath);
    if (!docFile.open(QIODevice::ReadOnly))
    {
        if (outError)
        {
            *outError = QString("Could not read pose document: %1").arg(docPath);
        }
        return false;
    }
    QJsonObject doc = QJsonDocument::fromJson(docFile.readAll()).object();
    docFile.close();

    const QString sketchPath = doc.value("sketch_path").toString();
    if (sketchPath.isEmpty() || !QFileInfo::exists(sketchPath))
    {
        if (outError)
        {
            *outError = QStringLiteral("The pose document has no readable sketch image path, so it cannot be edited.");
        }
        return false;
    }

    EditorOpenGuard openGuard;

    // Sync live bone angles, figure selection, and camera from the active scene.
    const QString figName = doc.value("figure").toString();
    const QJsonObject skelResp = DazBridgeService::instance().executeCommand(
        QStringLiteral("get_figure_skeleton"),
        figName.isEmpty() ? QJsonObject() : QJsonObject{{"figure_name", figName}}
    );
    if (skelResp.value("ok").toBool(false))
    {
        if (skelResp.value("bones").isObject())
        {
            doc["rotations"] = skelResp.value("bones").toObject();
        }
        const QString liveFig = skelResp.value("figure").toObject().value("name").toString();
        if (!liveFig.isEmpty())
        {
            doc["figure"] = liveFig;
        }
    }
    const QJsonObject camResp = DazBridgeService::instance().executeCommand(
        QStringLiteral("get_camera_state"),
        QJsonObject()
    );
    if (camResp.value("ok").toBool(false))
    {
        doc["camera"] = camResp;
    }

    const QJsonObject kpsObj = doc.value("keypoints").toObject();
    DazBridgeService::instance().executeCommand(
        QStringLiteral("set_sketch_frame"),
        QJsonObject{{"sketch_path", sketchPath}}
    );
    const QString modelPreviewPath = QDir::tempPath() + QStringLiteral("/sketch2pose_review_model.png");
    DazBridgeService::instance().executeCommand(
        QStringLiteral("render_viewport_preview"),
        QJsonObject{{"output_path", modelPreviewPath}}
    );

    QJsonObject actualLandmarks;
    QImage modelImg(modelPreviewPath);
    if (!modelImg.isNull() && !kpsObj.isEmpty())
    {
        QJsonArray names;
        for (auto it = kpsObj.constBegin(); it != kpsObj.constEnd(); ++it)
        {
            names.append(it.key());
        }
        const QJsonObject lmResp = DazBridgeService::instance().executeCommand(
            QStringLiteral("get_landmark_positions"),
            QJsonObject{{"names", names}, {"figure_name", doc.value("figure").toString()}}
        );
        const QJsonObject uvRect = lmResp.value("uvRect").toObject();
        if (uvRect.value("w").toDouble() > 0.05 && uvRect.value("h").toDouble() > 0.05)
        {
            const int cw = modelImg.width();
            const int ch = modelImg.height();
            const QRect cropRect(
                qRound(uvRect.value("x").toDouble() * cw),
                qRound(uvRect.value("y").toDouble() * ch),
                qRound(uvRect.value("w").toDouble() * cw),
                qRound(uvRect.value("h").toDouble() * ch)
            );
            modelImg = modelImg.copy(cropRect.intersected(modelImg.rect()));
            modelImg.save(modelPreviewPath);
        }
        const QJsonObject landmarks = lmResp.value("landmarks").toObject();
        for (auto it = landmarks.constBegin(); it != landmarks.constEnd(); ++it)
        {
            const QJsonArray actArr = it.value().toObject().value("screenPos").toArray();
            if (actArr.size() >= 2)
            {
                actualLandmarks[it.key()] = actArr;
            }
        }
    }

    QWidget* owner = parent ? parent : (dzApp ? dzApp->getInterface() : nullptr);
    KeypointEditorDialog dlg(docPath, doc, modelPreviewPath, actualLandmarks, owner);
    if (dlg.exec() != QDialog::Accepted)
    {
        return false;
    }

    if (outFinalDocPath)
    {
        *outFinalDocPath = dlg.documentPath().isEmpty() ? docPath : dlg.documentPath();
    }
    if (outFinalDoc)
    {
        *outFinalDoc = dlg.finalDocument();
    }
    return true;
}
