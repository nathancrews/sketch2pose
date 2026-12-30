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

#include <QDialog>
#include <QImage>
#include <QJsonObject>
#include <QMap>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;
class QWidget;

/**
 * Interactive 2D keypoint canvas allowing the user to drag/slide green joint dots
 * directly on the sketch/photo image, add/remove joints, zoom/pan, and toggle through-lines.
 */
class KeypointCanvasWidget : public QWidget
{
    Q_OBJECT
public:
    explicit KeypointCanvasWidget(
        const QImage& image,
        const QMap<QString, QPointF>& initialKeypoints,
        QWidget* parent = nullptr
    );

    QMap<QString, QPointF> keypoints() const { return m_keypoints; }
    void setKeypoints(const QMap<QString, QPointF>& kps);
    void setPendingAddJoint(const QString& jointName);
    void setShowThroughLines(bool show);
    void setShowLabels(bool show);
    void setZoom(double zoom, const QPointF& anchor = QPointF());
    void resetView();
    double zoom() const { return m_zoom; }

signals:
    void statusChanged(const QString& text);
    void keypointsModified();
    void jointAdded(const QString& jointName);
    void zoomChanged(double zoom);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    QRectF imageDrawRect() const;
    QPointF uvToWidget(const QPointF& uv) const;
    QPointF widgetToUv(const QPointF& pos) const;
    QString hitTestJoint(const QPointF& pos) const;

    QImage m_image;
    QMap<QString, QPointF> m_keypoints;
    QString m_activeJoint;
    QString m_hoverJoint;
    QString m_pendingAddJoint;
    QPointF m_dragStartUv;
    bool m_showThroughLines = true;
    bool m_showLabels = true;
    double m_zoom = 1.0;
    QPointF m_pan{0.0, 0.0};
    bool m_panning = false;
    QPointF m_lastPanPos;
};

/**
 * Interactive 3D viewport preview showing actual orange joint dots vs green target circles.
 * Dragging an orange joint dot nudges that limb/head/finger directly in 3D via the S2P Bridge.
 */
class ModelPreviewWidget : public QWidget
{
    Q_OBJECT
public:
    explicit ModelPreviewWidget(
        const QImage& modelImage,
        const QMap<QString, QPointF>& targetKeypoints,
        const QMap<QString, QPointF>& actualKeypoints,
        QWidget* parent = nullptr
    );

    void updateSnapshot(
        const QImage& modelImage,
        const QMap<QString, QPointF>& targetKeypoints,
        const QMap<QString, QPointF>& actualKeypoints
    );

signals:
    void jointDragged(const QString& jointName, const QPointF& newUv);
    void statusChanged(const QString& text);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QRectF imageDrawRect() const;
    QPointF uvToWidget(const QPointF& uv) const;
    QPointF widgetToUv(const QPointF& pos) const;
    QString hitTestActualJoint(const QPointF& pos) const;

    QImage m_image;
    QMap<QString, QPointF> m_targets;
    QMap<QString, QPointF> m_actuals;
    QString m_activeJoint;
    QString m_hoverJoint;
};

/**
 * Unified Split-Screen 2D-to-3D Pose Editor:
 * - Left pane: Editable 2D keypoints, through-lines, zoom/pan, and depth/framing cues.
 * - Right pane: Live 3D viewport projection (orange actuals vs green targets) with direct 3D joint dragging.
 * - Modifying any 2D keypoint or cue dynamically enables "Apply Modified 2D Keypoints to 3D Pose"
 *   (and requires re-applying before "Accept and Set Pose" is unlocked).
 */
class KeypointEditorDialog : public QDialog
{
    Q_OBJECT
public:
    static bool isEditorOpen();
    static bool openDocumentModal(
        const QString& docPath,
        QWidget* parent = nullptr,
        QString* outFinalDocPath = nullptr,
        QJsonObject* outFinalDoc = nullptr,
        QString* outError = nullptr
    );

    explicit KeypointEditorDialog(
        const QString& docPath,
        const QJsonObject& poseDoc,
        const QString& modelPreviewPath,
        const QJsonObject& actualLandmarks,
        QWidget* parent = nullptr
    );

    QString documentPath() const { return m_docPath; }
    QJsonObject finalDocument() const { return m_doc; }
    QJsonObject correctedKeypointsJson() const;
    QJsonObject changedRotationsJson() const;
    QJsonObject depthHintsJson() const;
    QJsonObject poseIntentJson() const;
    QString framingValue() const;

private:
    void populateRotationTable(const QJsonObject& rotations);
    void addRotationRow(const QString& bone, double x, double y, double z);
    QJsonObject changedTableRotationsJson() const;
    void mark2DDirty(const QString& reason = QString());
    void updateActionButtonStates();
    void refresh3DPreviewFromLiveScene();
    void updateCameraReadout(const QJsonObject& camObj);
    void nudgeCamera(const QJsonObject& navParams, const QString& statusMsg);
    void onApplyModified2DKeypoints();
    void onAcceptAndSetPose();
    void onModelJointDragged(const QString& jointName, const QPointF& newUv);

    QString m_docPath;
    QJsonObject m_doc;
    QString m_sketchPath;
    QMap<QString, QPointF> m_initialMap;
    KeypointCanvasWidget* m_canvas = nullptr;
    ModelPreviewWidget* m_modelCanvas = nullptr;
    QString m_modelPreviewPath;
    QMap<QString, QPointF> m_actualMap;
    QJsonObject m_graphicalRotations;
    QComboBox* m_addJointCombo = nullptr;
    QCheckBox* m_throughLinesCheck = nullptr;
    QCheckBox* m_labelsCheck = nullptr;
    QComboBox* m_framingCombo = nullptr;
    QComboBox* m_rElbowDepth = nullptr;
    QComboBox* m_rHandDepth = nullptr;
    QComboBox* m_rPalmDepth = nullptr;
    QComboBox* m_lElbowDepth = nullptr;
    QComboBox* m_lHandDepth = nullptr;
    QComboBox* m_lPalmDepth = nullptr;
    QComboBox* m_rKneeDepth = nullptr;
    QComboBox* m_lKneeDepth = nullptr;
    QComboBox* m_rFootMode = nullptr;
    QComboBox* m_lFootMode = nullptr;
    QComboBox* m_headFacingCombo = nullptr;
    QComboBox* m_headLookCombo = nullptr;
    QComboBox* m_headLeanCombo = nullptr;
    QLabel* m_statusLabel = nullptr;
    QWidget* m_advancedRotPanel = nullptr;
    QTableWidget* m_rotTable = nullptr;
    QPushButton* m_apply2DBtn = nullptr;
    QPushButton* m_acceptBtn = nullptr;
    QLabel* m_camReadoutLabel = nullptr;
    QCheckBox* m_lockCameraCheck = nullptr;
    QMap<QString, QVector<double>> m_initialRotations;
    QMap<QString, QVector<double>> m_allInitialRotations;
    bool m_dirty2D = false;
    bool m_cameraAdjusted = false;
    double m_manualYawDeg = 0.0;
    double m_manualPitchDeg = 0.0;
};
