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
#include <QJsonObject>
#include <QObject>
#include <QString>

class DzBone;
class DzSkeleton;

/**
 * Thread-safe bridge to DAZ Studio's scene, skeleton, IK solver, content manager,
 * and 3D viewport. All mutations are marshaled onto the main GUI thread.
 */
class DazSceneBridge : public QObject
{
    Q_OBJECT
public:
    explicit DazSceneBridge(QObject* parent = nullptr);

    void setShuttingDown(bool shuttingDown) { m_shuttingDown.store(shuttingDown); }
    bool isShuttingDown() const { return m_shuttingDown.load(); }

    QJsonObject executeCommand(const QString& action, const QJsonObject& params);

private:
    QJsonObject executeOnMainThread(const QString& action, const QJsonObject& params);

    DzSkeleton* findFigure(const QString& figureName) const;
    DzBone* findBone(DzSkeleton* skel, const QString& boneName) const;
    void resetSkeletonPose(DzSkeleton* skel);
    void applyPoseIntentInternal(DzSkeleton* skel, const QJsonObject& intent);
    QJsonObject solveLimbIkInternal(DzSkeleton* skel, const QJsonObject& params);

    QJsonObject handleStatus();
    QJsonObject handleListContentModels(const QJsonObject& params);
    QJsonObject handleSelectOrLoadModel(const QJsonObject& params);
    QJsonObject handleGetFigureSkeleton(const QJsonObject& params);
    QJsonObject handleGetJointPositions(const QJsonObject& params);
    QJsonObject handlePoseLimbIk(const QJsonObject& params);
    QJsonObject handleNudgeLandmark3d(const QJsonObject& params);
    QJsonObject handleResetPose(const QJsonObject& params);
    QJsonObject handleApplyPose(const QJsonObject& params);
    QJsonObject handlePoseFigureBatch(const QJsonObject& params);
    QJsonObject handleFitCameraAndCoreToKeypoints(const QJsonObject& params);
    QJsonObject handleCalibrateLandmarks(const QJsonObject& params);
    QJsonObject handleCalibrateRotations(const QJsonObject& params);
    QJsonObject handleSolvePose(const QJsonObject& params);
    QJsonObject handleLaunchPoseEditor(const QJsonObject& params);
    QJsonObject handleCapturePoseDocument(const QJsonObject& params);
    QJsonObject handleSetSketchFrame(const QJsonObject& params);
    QJsonObject handleGetLandmarkPositions(const QJsonObject& params);
    QJsonObject handleSelfTestRoundtrip(const QJsonObject& params);
    QJsonObject handleSetCameraView(const QJsonObject& params);
    QJsonObject handleGetCameraState();
    QJsonObject handleNavigateCamera(const QJsonObject& params);
    QJsonObject handleRenderViewportPreview(const QJsonObject& params);
    QJsonObject handleRunDazScript(const QJsonObject& params);

    std::atomic<bool> m_shuttingDown{false};
};
