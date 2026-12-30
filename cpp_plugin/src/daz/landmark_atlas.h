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

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "dzvec3.h"

class DzSkeleton;

/**
 * Landmark atlas: the single source of truth that maps a visible image landmark name
 * (for example "nose", "head", "r_mid_tip") to a physical point rigidly attached to a Genesis 9 bone.
 *
 * Each landmark is stored as (bone, local offset in that bone's frame). Offsets are measured once per
 * figure from the rest-pose mesh (nose tip, chin, head top, fingertips, toes) or from joint origins.
 * Calibration is non-destructive: current bone rotations are saved, zeroed, measured, and restored.
 */
class LandmarkAtlas
{
public:
    // Measure all landmarks for this figure. Returns a diagnostic report (always populated).
    static bool calibrate(DzSkeleton* skel, QJsonObject* report);

    static bool isCalibrated(const DzSkeleton* skel);

    // Calibrate only if this figure has not been calibrated yet.
    static bool ensureCalibrated(DzSkeleton* skel);

    // Normalize an LLM keypoint name to the atlas keypoint vocabulary ("l_eye" -> "eye_l", "forehead" -> "brow", ...).
    static QString canonicalKeypointName(const QString& keypointName);

    // Map an LLM keypoint name to an atlas landmark name ("head" -> "head_center", "r_fingertip" -> "r_mid_tip", ...).
    static QString resolveAlias(const QString& keypointName);

    // Live world position of a landmark in the figure's current pose. camPos selects the near-side "cheekbone".
    static bool world(DzSkeleton* skel, const QString& name, const DzVec3& camPos, DzVec3& out);

    static QStringList names();

    // Last calibration report for a figure (empty object when not calibrated).
    static QJsonObject lastReport(const DzSkeleton* skel);
};
