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

#include "daz/daz_scene_bridge.h"
#include "daz/daz_bridge_service.h"
#include "daz/landmark_atlas.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMetaObject>
#include <QPointer>
#include <QSet>
#include <QThread>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <vector>

#include "dsqtvaluetypes.h"
#include "dz3dviewport.h"
#include "dzapp.h"
#include "dzbone.h"
#include "dzbox3.h"
#include "dzcamera.h"
#include "dzcontentmgr.h"
#include "dzfloatproperty.h"
#include "dzmainwindow.h"
#include "dznode.h"
#include "dzquat.h"
#include "dzrotationorder.h"
#include "dzscene.h"
#include "dzscript.h"
#include "dzskeleton.h"
#include "dzundostack.h"
#include "dzvec3.h"
#include "dzviewport.h"
#include "dzviewportmgr.h"

namespace {

// Figure whose clavicles/shoulders were fitted by fit_camera_and_core_to_keypoints (kept by limb IK).
QPointer<DzSkeleton> g_coreFittedSkel;

// Aspect ratio (width / height) of the reference image. When > 0, all [u, v] keypoints are defined inside a
// centered viewport rectangle with this aspect so image proportions are preserved (no x/y stretching).
double g_sketchAspect = 0.0;

// Shared data folder (same one the MCP adapter uses for previews & pose documents).
QString bridgeDataDir()
{
    return QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA")) + QStringLiteral("/Sketch2Pose");
}

bool writeJsonFile(const QString& path, const QJsonObject& obj)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return false;
    }
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    return true;
}

QJsonObject readJsonFile(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
    {
        return QJsonObject();
    }
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool isNonCharacterAssetDir(const QString& dirNameLower, const QString& queryLower)
{
    static const QStringList skipDirs{
        "materials", "poses", "pose", "clothing", "hair", "expressions",
        "props", "anatomy", "wearables", "morphs", "scripts", "lights",
        "cameras", "shaders", "uv sets", "lash", "eyebrows", "accessories"
    };
    for (const QString& s : skipDirs)
    {
        if (dirNameLower.contains(s) && (queryLower.isEmpty() || !queryLower.contains(s)))
        {
            return true;
        }
    }
    return false;
}

bool matchesModelQuery(const QString& fullPathLower, const QString& fileNameLower, const QString& queryLower)
{
    if (queryLower.isEmpty())
    {
        return true;
    }
    if (fullPathLower.contains(queryLower) || fileNameLower.contains(queryLower))
    {
        return true;
    }
    if (queryLower.contains("female") || queryLower.contains("woman") || queryLower.contains("girl"))
    {
        if (fullPathLower.contains("genesis 8 female") ||
            fullPathLower.contains("genesis 9") ||
            fileNameLower.contains("feminine") ||
            fileNameLower.contains("laura") ||
            fileNameLower.contains("victoria"))
        {
            return true;
        }
    }
    if (queryLower.contains("male") && !queryLower.contains("female"))
    {
        if (fullPathLower.contains("genesis 8 male") ||
            fileNameLower.contains("masculine") ||
            fileNameLower.contains("michael"))
        {
            return true;
        }
    }
    return false;
}

void collectDufFiles(
    const QString& dirPath,
    const QString& queryLower,
    QJsonArray& out,
    QSet<QString>& seenPaths,
    int maxResults,
    int depth)
{
    if (out.size() >= maxResults || depth > 3)
    {
        return;
    }
    QDir dir(dirPath);
    if (!dir.exists())
    {
        return;
    }
    const QStringList files = dir.entryList(QStringList() << "*.duf", QDir::Files);
    for (const QString& f : files)
    {
        if (out.size() >= maxResults)
        {
            return;
        }
        const QString fullPath = QDir::cleanPath(dir.filePath(f));
        const QString normKey = fullPath.toLower();
        if (seenPaths.contains(normKey))
        {
            continue;
        }
        const QString fileLower = QFileInfo(f).completeBaseName().toLower();
        if (fileLower.startsWith("!") || fileLower.contains("preset") && !queryLower.contains("preset"))
        {
            continue;
        }
        if (matchesModelQuery(normKey, fileLower, queryLower))
        {
            seenPaths.insert(normKey);
            QJsonObject item;
            item["name"] = QFileInfo(f).completeBaseName();
            item["path"] = fullPath;
            out.append(item);
        }
    }
    const QStringList subdirs = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& sub : subdirs)
    {
        if (out.size() >= maxResults)
        {
            return;
        }
        if (isNonCharacterAssetDir(sub.toLower(), queryLower))
        {
            continue;
        }
        collectDufFiles(dir.filePath(sub), queryLower, out, seenPaths, maxResults, depth + 1);
    }
}

QJsonArray vecToJson(const DzVec3& v, int decimals = 2)
{
    const double scale = std::pow(10.0, decimals);
    QJsonArray arr;
    arr.append(std::round(v.m_x * scale) / scale);
    arr.append(std::round(v.m_y * scale) / scale);
    arr.append(std::round(v.m_z * scale) / scale);
    return arr;
}

bool isPrimaryBodyFigure(const DzSkeleton* skel)
{
    if (!skel)
    {
        return false;
    }
    if (qobject_cast<const DzSkeleton*>(skel->getNodeParent()) != nullptr)
    {
        return false;
    }
    const QString lowerName = skel->getName().toLower();
    if (lowerName.contains("eyebrow") || lowerName.contains("eyelash")
        || lowerName.endsWith("eyes") || lowerName.endsWith("mouth")
        || lowerName.endsWith("tear"))
    {
        return false;
    }
    return skel->getAllBones().size() >= 30;
}

bool clampBoneRotationsToLimits(DzBone* bone, bool clampToRange = true)
{
    if (!bone)
    {
        return false;
    }
    bool clamped = false;
    DzFloatProperty* ctrls[3] = {
        bone->getXRotControl(),
        bone->getYRotControl(),
        bone->getZRotControl()
    };
    for (int i = 0; i < 3; ++i)
    {
        DzFloatProperty* c = ctrls[i];
        if (!c)
        {
            continue;
        }
        float val = c->getValue();
        while (val > 180.0f)
        {
            val -= 360.0f;
        }
        while (val < -180.0f)
        {
            val += 360.0f;
        }
        c->setValue(val);

        if (clampToRange)
        {
            const float minV = c->getMin();
            const float maxV = c->getMax();
            if (minV < maxV)
            {
                if (val < minV)
                {
                    c->setValue(minV);
                    clamped = true;
                }
                else if (val > maxV)
                {
                    c->setValue(maxV);
                    clamped = true;
                }
            }
        }
    }
    return clamped;
}

QJsonObject boneRotJson(DzBone* bone)
{
    if (!bone)
    {
        return QJsonObject();
    }
    auto round2 = [](double v) {
        return std::round(v * 100.0) / 100.0;
    };
    return QJsonObject{
        {"x", round2(bone->getXRotControl()->getValue())},
        {"y", round2(bone->getYRotControl()->getValue())},
        {"z", round2(bone->getZRotControl()->getValue())}
    };
}

struct ViewportCameraProj
{
    bool valid = false;
    DzVec3 camPos{0.0f, 0.0f, 0.0f};
    DzVec3 camRight{1.0f, 0.0f, 0.0f};
    DzVec3 camUp{0.0f, 1.0f, 0.0f};
    DzVec3 camFwd{0.0f, 0.0f, -1.0f};
    int vw = 1280;
    int vh = 720;
    QRect af{0, 0, 1280, 720};
    double rx = 0.0;
    double ry = 0.0;
    double rw = 1280.0;
    double rh = 720.0;
    double tanHalfAfX = 0.277;
    double tanHalfAfY = 0.220;

    static ViewportCameraProj fromViewport(Dz3DViewport* vp3d, DzCamera* cam)
    {
        ViewportCameraProj p;
        if (!cam)
        {
            return p;
        }
        p.valid = true;
        p.camPos = cam->getWSPos();
        const DzQuat camRot = cam->getWSRot();
        p.camRight = camRot.getXAxis();
        p.camUp = camRot.getYAxis();
        p.camFwd = DzVec3(0.0f, 0.0f, 0.0f) - camRot.getZAxis();
        p.camRight.normalize();
        p.camUp.normalize();
        p.camFwd.normalize();

        p.vw = (vp3d && vp3d->width() > 4) ? vp3d->width() : 1280;
        p.vh = (vp3d && vp3d->height() > 4) ? vp3d->height() : 720;
        QRect aspectRect(0, 0, p.vw, p.vh);
        if (vp3d)
        {
            QRect r = vp3d->getAspectFrameRect().getValue();
            if (r.width() > 4 && r.height() > 4)
            {
                const double dpr = std::max(1.0, static_cast<double>(vp3d->devicePixelRatioF()));
                const int physW = qRound(static_cast<double>(p.vw) * dpr);
                const bool physCentered = (dpr > 1.01)
                    && (std::abs((r.x() + r.right()) - physW) < std::abs((r.x() + r.right()) - p.vw));
                if (dpr > 1.01 && (r.right() > p.vw + 2 || r.bottom() > p.vh + 2 || physCentered))
                {
                    r = QRect(
                        qRound(r.x() / dpr),
                        qRound(r.y() / dpr),
                        qRound(r.width() / dpr),
                        qRound(r.height() / dpr)
                    );
                }
                aspectRect = r;
            }
        }
        p.af = aspectRect;

        p.rx = 0.0;
        p.ry = 0.0;
        p.rw = static_cast<double>(p.vw);
        p.rh = static_cast<double>(p.vh);
        if (g_sketchAspect > 0.05)
        {
            const double viewAspect = static_cast<double>(p.vw) / static_cast<double>(std::max(1, p.vh));
            if (viewAspect > g_sketchAspect)
            {
                p.rh = static_cast<double>(p.vh);
                p.rw = p.rh * g_sketchAspect;
            }
            else
            {
                p.rw = static_cast<double>(p.vw);
                p.rh = p.rw / g_sketchAspect;
            }
            p.rx = (static_cast<double>(p.vw) - p.rw) * 0.5;
            p.ry = (static_cast<double>(p.vh) - p.rh) * 0.5;
        }
        const double focal = std::max(1.0, static_cast<double>(cam->getFocalLength()));
        const double frameW = std::max(1.0, static_cast<double>(cam->getFrameWidth()));
        p.tanHalfAfY = (frameW * 0.5) / focal;
        const double afAspect = static_cast<double>(std::max(1, p.af.width()))
            / static_cast<double>(std::max(1, p.af.height()));
        p.tanHalfAfX = p.tanHalfAfY * std::max(0.05, afAspect);
        return p;
    }

    bool projectPoint(const DzVec3& wsPos, double& outU, double& outV, double& outDepthCm) const
    {
        if (!valid)
        {
            return false;
        }
        const DzVec3 rel = wsPos - camPos;
        const double cx = rel.dot(camRight);
        const double cy = rel.dot(camUp);
        const double depth = rel.dot(camFwd);
        outDepthCm = depth;
        if (depth <= 1.0)
        {
            return false;
        }
        const double uAf = 0.5 + 0.5 * (cx / (depth * tanHalfAfX));
        const double vAf = 0.5 - 0.5 * (cy / (depth * tanHalfAfY));
        outU = (static_cast<double>(af.x()) + uAf * static_cast<double>(af.width()) - rx) / rw;
        outV = (static_cast<double>(af.y()) + vAf * static_cast<double>(af.height()) - ry) / rh;
        return true;
    }

    DzVec3 unprojectScreenUv(double u, double v, double targetDepthCm) const
    {
        const double uAf = (rx + u * rw - static_cast<double>(af.x()))
            / static_cast<double>(std::max(1, af.width()));
        const double vAf = (ry + v * rh - static_cast<double>(af.y()))
            / static_cast<double>(std::max(1, af.height()));
        const double nx = (uAf - 0.5) * 2.0 * tanHalfAfX;
        const double ny = (0.5 - vAf) * 2.0 * tanHalfAfY;
        const double depth = std::max(5.0, targetDepthCm);
        return camPos
            + camFwd * static_cast<float>(depth)
            + camRight * static_cast<float>(depth * nx)
            + camUp * static_cast<float>(depth * ny);
    }
};

// Pseudo-Huber style robust loss: quadratic near zero, linear for large residuals so one bad keypoint cannot dominate.
double huber(double x, double delta = 6.0)
{
    const double a = std::abs(x);
    return a <= delta ? x * x : delta * (2.0 * a - delta);
}

double vecLenSq(const DzVec3& v)
{
    return static_cast<double>(v.m_x) * v.m_x
        + static_cast<double>(v.m_y) * v.m_y
        + static_cast<double>(v.m_z) * v.m_z;
}

double pointSegmentDist(const DzVec3& pt, const DzVec3& a, const DzVec3& b, DzVec3* outNearest = nullptr)
{
    const DzVec3 ab = b - a;
    const double abLenSq = vecLenSq(ab);
    double t = 0.0;
    if (abLenSq > 1e-6)
    {
        t = std::clamp(static_cast<double>((pt - a).dot(ab)) / abLenSq, 0.0, 1.0);
    }
    const DzVec3 nearest = a + ab * static_cast<float>(t);
    if (outNearest)
    {
        *outNearest = nearest;
    }
    return std::sqrt(vecLenSq(pt - nearest));
}

DzBone* findBoneAny(DzSkeleton* skel, const QString& name);

QJsonObject evaluateBodyCollisions(DzSkeleton* skel)
{
    QJsonArray violations;
    if (!skel)
    {
        return QJsonObject{{"poseValid", true}, {"violations", violations}};
    }

    DzBone* sp2 = findBoneAny(skel, "spine2");
    DzBone* sp4 = findBoneAny(skel, "spine4");
    DzBone* nk1 = findBoneAny(skel, "neck1");
    DzBone* hd = findBoneAny(skel, "head");

    const bool hasTorso = (sp2 && sp4);
    const DzVec3 torsoA = hasTorso ? sp2->getWSPos() : DzVec3(0, 0, 0);
    const DzVec3 torsoB = hasTorso ? sp4->getWSPos() : DzVec3(0, 0, 0);
    const double torsoRad = 15.0;

    const bool hasHead = (nk1 && hd);
    const DzVec3 headA = hasHead ? nk1->getWSPos() : DzVec3(0, 0, 0);
    const DzVec3 headB = hasHead ? (hd->getWSPos() + DzVec3(0.0f, 10.0f, 0.0f)) : DzVec3(0, 0, 0);
    const double headRad = 12.8;

    const char* checkBones[6] = {
        "l_hand", "l_mid3", "l_thumb3",
        "r_hand", "r_mid3", "r_thumb3"
    };

    for (int i = 0; i < 6; ++i)
    {
        DzBone* b = findBoneAny(skel, checkBones[i]);
        if (!b)
        {
            continue;
        }
        const DzVec3 pos = b->getWSPos();
        const QString bName = b->getName();
        const QString limbName = bName.startsWith("l_") ? QStringLiteral("left_arm") : QStringLiteral("right_arm");

        if (hasHead)
        {
            const double dHead = pointSegmentDist(pos, headA, headB);
            if (dHead < headRad)
            {
                const double pen = std::round((headRad - dHead) * 10.0) / 10.0;
                violations.append(QJsonObject{
                    {"bone", bName},
                    {"limb", limbName},
                    {"region", "head_cheek_neck"},
                    {"distanceCm", std::round(dHead * 10.0) / 10.0},
                    {"requiredCm", headRad},
                    {"penetrationCm", pen},
                    {"suggestion", QString("%1 is %2 cm inside the head/cheek/neck. Move %3 screen_uv outward away from the head or set depth_offset_cm negative (-14) to tuck behind or positive (+12) in front.")
                        .arg(bName).arg(pen).arg(limbName)}
                });
            }
        }
        if (hasTorso)
        {
            const double dTorso = pointSegmentDist(pos, torsoA, torsoB);
            if (dTorso < torsoRad)
            {
                const double pen = std::round((torsoRad - dTorso) * 10.0) / 10.0;
                violations.append(QJsonObject{
                    {"bone", bName},
                    {"limb", limbName},
                    {"region", "chest_torso"},
                    {"distanceCm", std::round(dTorso * 10.0) / 10.0},
                    {"requiredCm", torsoRad},
                    {"penetrationCm", pen},
                    {"suggestion", QString("%1 is %2 cm inside the chest/torso. Adjust %3 screen_uv or depth_offset_cm so the hand clears the torso.")
                        .arg(bName).arg(pen).arg(limbName)}
                });
            }
        }
    }

    return QJsonObject{
        {"poseValid", violations.isEmpty()},
        {"violations", violations}
    };
}

void updateLimbChain(DzSkeleton* skel, DzBone* clavicle, DzBone* upper, DzBone* lower, DzBone* end, bool fullSkel = false)
{
    if (fullSkel && skel)
    {
        skel->update();
        return;
    }
    if (clavicle)
    {
        clavicle->update();
    }
    if (upper)
    {
        upper->update();
    }
    if (lower)
    {
        lower->update();
    }
    if (end)
    {
        end->update();
    }
}

void applyDsonWorldDeltaBestCandidate(
    DzSkeleton* skel,
    DzBone* clavicle,
    DzBone* upper,
    DzBone* lower,
    DzBone* end,
    const DzVec3& p0,
    const DzQuat& restWSRot,
    const DzQuat& qWorldDelta,
    const DzVec3& desiredElbowDir,
    const DzVec3* targetEndPosOrNull,
    const DzVec3* desiredElbowPosOrNull,
    bool clampToLimits)
{
    if (!skel || !upper || !lower)
    {
        return;
    }

    const DzRotationOrder order = upper->getRotationOrder();
    const DzQuat ori = upper->getOrientation();
    const DzQuat oriInv = ori.inverse();
    const DzQuat restInv = restWSRot.inverse();

    const DzQuat localCandidates[3] = {
        restInv * qWorldDelta * restWSRot,
        restWSRot * qWorldDelta * restInv,
        qWorldDelta
    };

    double bestScore = -1e18;
    DzVec3 bestDeg(
        upper->getXRotControl()->getValue(),
        upper->getYRotControl()->getValue(),
        upper->getZRotControl()->getValue()
    );

    for (int l = 0; l < 3; ++l)
    {
        const DzQuat& qLocal = localCandidates[l];
        const DzQuat eulerCandidates[3] = {
            oriInv * qLocal * ori,
            ori * qLocal * oriInv,
            qLocal
        };

        for (int e = 0; e < 3; ++e)
        {
            DzVec3 rad;
            eulerCandidates[e].getValue(order, rad);
            const float dx = static_cast<float>(qRadiansToDegrees(rad.m_x));
            const float dy = static_cast<float>(qRadiansToDegrees(rad.m_y));
            const float dz = static_cast<float>(qRadiansToDegrees(rad.m_z));

            upper->getXRotControl()->setValue(dx);
            upper->getYRotControl()->setValue(dy);
            upper->getZRotControl()->setValue(dz);
            clampBoneRotationsToLimits(upper, clampToLimits);
            updateLimbChain(skel, clavicle, upper, lower, end, true);

            double score = -1e18;
            if (targetEndPosOrNull && end)
            {
                const DzVec3 endDiff = end->getWSPos() - (*targetEndPosOrNull);
                double errSq = vecLenSq(endDiff);
                if (desiredElbowPosOrNull)
                {
                    const DzVec3 elbDiff = lower->getWSPos() - (*desiredElbowPosOrNull);
                    errSq += 0.20 * vecLenSq(elbDiff);
                }
                score = -errSq;
            }
            else
            {
                DzVec3 actualDir = lower->getWSPos() - p0;
                if (actualDir.length() > 1e-4f)
                {
                    actualDir.normalize();
                    score = actualDir.dot(desiredElbowDir);
                }
            }

            if (score > bestScore)
            {
                bestScore = score;
                bestDeg = DzVec3(
                    upper->getXRotControl()->getValue(),
                    upper->getYRotControl()->getValue(),
                    upper->getZRotControl()->getValue()
                );
            }
        }
    }

    upper->getXRotControl()->setValue(bestDeg.m_x);
    upper->getYRotControl()->setValue(bestDeg.m_y);
    upper->getZRotControl()->setValue(bestDeg.m_z);
    updateLimbChain(skel, clavicle, upper, lower, end, true);
}

DzBone* findBoneAny(DzSkeleton* skel, const QString& name)
{
    if (!skel)
    {
        return nullptr;
    }
    if (DzBone* b = skel->findBone(name))
    {
        return b;
    }
    const QString lower = name.toLower();
    const DzBoneList all = skel->getAllBones();
    for (DzBone* b : all)
    {
        if (b && b->getName().toLower() == lower)
        {
            return b;
        }
    }
    return nullptr;
}

QJsonObject computePoseSummary(DzSkeleton* skel, const ViewportCameraProj& proj)
{
    QJsonObject poseSummary;
    if (!skel || !proj.valid)
    {
        return poseSummary;
    }
    const DzVec3 towardCam = DzVec3(0.0f, 0.0f, 0.0f) - proj.camFwd;
    DzBone* chestBone = findBoneAny(skel, "spine4");
    if (!chestBone)
    {
        chestBone = findBoneAny(skel, "spine3");
    }
    if (!chestBone)
    {
        chestBone = findBoneAny(skel, "hip");
    }
    if (chestBone)
    {
        DzVec3 chestFwd = chestBone->getWSRot().getZAxis();
        chestFwd.normalize();
        const double chestRight = chestFwd.dot(proj.camRight);
        const double chestFront = chestFwd.dot(towardCam);
        const double chestYawDeg = qRadiansToDegrees(std::atan2(chestRight, chestFront));
        const double torsoPitchDeg = qRadiansToDegrees(
            std::asin(std::clamp(static_cast<double>(-chestFwd.m_y), -1.0, 1.0))
        );
        QString chestFacing = QStringLiteral("center_front");
        if (chestFront < -0.15)
        {
            chestFacing = QStringLiteral("away_showing_back");
        }
        else if (chestYawDeg < -12.0)
        {
            chestFacing = QStringLiteral("viewer_left");
        }
        else if (chestYawDeg > 12.0)
        {
            chestFacing = QStringLiteral("viewer_right");
        }
        poseSummary["chestFacingOnScreen"] = chestFacing;
        poseSummary["chestYawOnScreenDeg"] = std::round(chestYawDeg * 10.0) / 10.0;
        poseSummary["torsoPitchDeg"] = std::round(torsoPitchDeg * 10.0) / 10.0;
    }

    if (DzBone* headBone = findBoneAny(skel, "head"))
    {
        DzVec3 headFwd = headBone->getWSRot().getZAxis();
        headFwd.normalize();
        const double headRight = headFwd.dot(proj.camRight);
        const double headFront = headFwd.dot(towardCam);
        const double headYawDeg = qRadiansToDegrees(std::atan2(headRight, headFront));
        const double headPitchDeg = qRadiansToDegrees(
            std::asin(std::clamp(static_cast<double>(headFwd.m_y), -1.0, 1.0))
        );
        QString headFacing = QStringLiteral("center_front");
        if (headYawDeg < -65.0 && headYawDeg > -125.0)
        {
            headFacing = QStringLiteral("profile_viewer_left");
        }
        else if (headYawDeg <= -15.0 && headYawDeg >= -65.0)
        {
            headFacing = QStringLiteral("three_quarter_viewer_left");
        }
        else if (headYawDeg > 65.0 && headYawDeg < 125.0)
        {
            headFacing = QStringLiteral("profile_viewer_right");
        }
        else if (headYawDeg >= 15.0 && headYawDeg <= 65.0)
        {
            headFacing = QStringLiteral("three_quarter_viewer_right");
        }
        else if (std::abs(headYawDeg) >= 125.0)
        {
            headFacing = QStringLiteral("away_from_camera");
        }
        poseSummary["headFacingOnScreen"] = headFacing;
        poseSummary["headYawOnScreenDeg"] = std::round(headYawDeg * 10.0) / 10.0;
        poseSummary["headPitchDeg"] = std::round(headPitchDeg * 10.0) / 10.0;
    }
    return poseSummary;
}

} // namespace

DazSceneBridge::DazSceneBridge(QObject* parent)
    : QObject(parent)
{
}

QJsonObject DazSceneBridge::executeCommand(const QString& action, const QJsonObject& params)
{
    if (m_shuttingDown.load() || !QCoreApplication::instance() || QCoreApplication::closingDown())
    {
        return QJsonObject{{"ok", false}, {"error", "DAZ Studio is shutting down."}};
    }

    if (QThread::currentThread() == QCoreApplication::instance()->thread())
    {
        return executeOnMainThread(action, params);
    }

    QJsonObject result;
    QMetaObject::invokeMethod(
        this,
        [this, &result, action, params]() {
            if (m_shuttingDown.load() || QCoreApplication::closingDown())
            {
                result = QJsonObject{{"ok", false}, {"error", "DAZ Studio is shutting down."}};
                return;
            }
            result = executeOnMainThread(action, params);
        },
        Qt::BlockingQueuedConnection
    );
    return result;
}

QJsonObject DazSceneBridge::executeOnMainThread(const QString& action, const QJsonObject& params)
{
    if (action == "ping" || action == "get_status")
    {
        return handleStatus();
    }
    if (action == "list_content_models")
    {
        return handleListContentModels(params);
    }
    if (action == "select_or_load_model")
    {
        return handleSelectOrLoadModel(params);
    }
    if (action == "get_figure_skeleton")
    {
        return handleGetFigureSkeleton(params);
    }
    if (action == "get_joint_positions")
    {
        return handleGetJointPositions(params);
    }
    if (action == "pose_limb_ik")
    {
        return handlePoseLimbIk(params);
    }
    if (action == "nudge_landmark_3d")
    {
        return handleNudgeLandmark3d(params);
    }
    if (action == "reset_pose")
    {
        return handleResetPose(params);
    }
    if (action == "apply_pose")
    {
        return handleApplyPose(params);
    }
    if (action == "pose_figure_batch")
    {
        return handlePoseFigureBatch(params);
    }
    if (action == "fit_camera_and_core_to_keypoints")
    {
        return handleFitCameraAndCoreToKeypoints(params);
    }
    if (action == "set_sketch_frame")
    {
        return handleSetSketchFrame(params);
    }
    if (action == "calibrate_landmarks")
    {
        return handleCalibrateLandmarks(params);
    }
    if (action == "solve_pose")
    {
        return handleSolvePose(params);
    }
    if (action == "launch_pose_editor")
    {
        return handleLaunchPoseEditor(params);
    }
    if (action == "capture_pose_document")
    {
        return handleCapturePoseDocument(params);
    }
    if (action == "calibrate_rotations")
    {
        return handleCalibrateRotations(params);
    }
    if (action == "get_landmark_positions")
    {
        return handleGetLandmarkPositions(params);
    }
    if (action == "selftest_roundtrip")
    {
        return handleSelfTestRoundtrip(params);
    }
    if (action == "set_camera_view")
    {
        return handleSetCameraView(params);
    }
    if (action == "get_camera_state")
    {
        return handleGetCameraState();
    }
    if (action == "navigate_camera")
    {
        return handleNavigateCamera(params);
    }
    if (action == "render_viewport_preview")
    {
        return handleRenderViewportPreview(params);
    }
    if (action == "run_daz_script")
    {
        return handleRunDazScript(params);
    }

    return QJsonObject{{"ok", false}, {"error", QString("Unknown action: %1").arg(action)}};
}

DzSkeleton* DazSceneBridge::findFigure(const QString& figureName) const
{
    if (!dzScene)
    {
        return nullptr;
    }

    const int nNodes = dzScene->getNumNodes();
    QList<DzSkeleton*> allSkeletons;
    QList<DzSkeleton*> primarySkeletons;
    for (int i = 0; i < nNodes; ++i)
    {
        if (auto* skel = qobject_cast<DzSkeleton*>(dzScene->getNode(i)))
        {
            allSkeletons.append(skel);
            if (isPrimaryBodyFigure(skel))
            {
                primarySkeletons.append(skel);
            }
        }
    }
    if (allSkeletons.isEmpty())
    {
        return nullptr;
    }

    const QList<DzSkeleton*>& searchList = primarySkeletons.isEmpty() ? allSkeletons : primarySkeletons;
    const QString trimmed = figureName.trimmed();
    if (!trimmed.isEmpty())
    {
        const QString lower = trimmed.toLower();
        // 1. Exact name or label match among primary figures first
        for (DzSkeleton* skel : searchList)
        {
            if (skel->getName().toLower() == lower || skel->getLabel().toLower() == lower)
            {
                return skel;
            }
        }
        // 2. Partial substring match (e.g. "Laura" -> "Laura for Genesis 9")
        for (DzSkeleton* skel : searchList)
        {
            if (skel->getName().toLower().contains(lower) || skel->getLabel().toLower().contains(lower))
            {
                return skel;
            }
        }
        // 3. Fallback to allSkeletons only if caller explicitly named a non-primary attachment
        if (!primarySkeletons.isEmpty())
        {
            for (DzSkeleton* skel : allSkeletons)
            {
                if (skel->getName().toLower() == lower || skel->getLabel().toLower() == lower)
                {
                    return skel;
                }
            }
        }
        // 4. If only one primary figure is in the scene, use it unless caller explicitly passed a .duf path
        if (searchList.size() == 1 && !lower.endsWith(".duf"))
        {
            return searchList.first();
        }
        return nullptr;
    }

    if (DzNode* sel = dzScene->getPrimarySelection())
    {
        if (auto* skel = qobject_cast<DzSkeleton*>(sel))
        {
            if (isPrimaryBodyFigure(skel) || primarySkeletons.isEmpty())
            {
                return skel;
            }
        }
        if (DzSkeleton* parentSkel = sel->getSkeleton())
        {
            if (isPrimaryBodyFigure(parentSkel) || primarySkeletons.isEmpty())
            {
                return parentSkel;
            }
        }
    }

    return searchList.first();
}

DzBone* DazSceneBridge::findBone(DzSkeleton* skel, const QString& boneName) const
{
    if (!skel)
    {
        return nullptr;
    }
    if (DzBone* exact = skel->findBone(boneName))
    {
        return exact;
    }
    const QString lower = boneName.toLower();
    const DzBoneList bones = skel->getAllBones();
    for (DzBone* b : bones)
    {
        if (b && (b->getName().toLower() == lower || b->getLabel().toLower() == lower))
        {
            return b;
        }
    }
    return nullptr;
}

void DazSceneBridge::resetSkeletonPose(DzSkeleton* skel)
{
    g_coreFittedSkel = nullptr;
    const DzBoneList bones = skel->getAllBones();
    for (DzBone* b : bones)
    {
        if (!b)
        {
            continue;
        }
        if (DzFloatProperty* p = b->getXRotControl())
        {
            p->setValue(0.0f);
        }
        if (DzFloatProperty* p = b->getYRotControl())
        {
            p->setValue(0.0f);
        }
        if (DzFloatProperty* p = b->getZRotControl())
        {
            p->setValue(0.0f);
        }
        if (b->getName().compare("hip", Qt::CaseInsensitive) == 0)
        {
            if (DzFloatProperty* p = b->getXPosControl())
            {
                p->setValue(0.0f);
            }
            if (DzFloatProperty* p = b->getYPosControl())
            {
                p->setValue(0.0f);
            }
            if (DzFloatProperty* p = b->getZPosControl())
            {
                p->setValue(0.0f);
            }
        }
    }
}

QJsonObject DazSceneBridge::handleStatus()
{
    QJsonArray figs;
    if (dzScene)
    {
        const int nNodes = dzScene->getNumNodes();
        for (int i = 0; i < nNodes; ++i)
        {
            if (auto* skel = qobject_cast<DzSkeleton*>(dzScene->getNode(i)))
            {
                if (!isPrimaryBodyFigure(skel) && qobject_cast<DzSkeleton*>(skel->getNodeParent()) != nullptr)
                {
                    continue;
                }
                figs.append(QJsonObject{
                    {"name", skel->getName()},
                    {"label", skel->getLabel()},
                    {"isSelected", skel->isSelected()},
                    {"isPrimary", isPrimaryBodyFigure(skel)},
                    {"boneCount", skel->getAllBones().size()}
                });
            }
        }
    }
    return QJsonObject{
        {"ok", true},
        {"bridgeType", "cpp_native_plugin"},
        {"dazVersion", dzApp ? dzApp->getVersionString() : QString()},
        {"sceneFile", dzScene ? dzScene->getFilename() : QString()},
        {"figures", figs}
    };
}

QJsonObject DazSceneBridge::handleListContentModels(const QJsonObject& params)
{
    DzContentMgr* contentMgr = dzApp ? dzApp->getContentMgr() : nullptr;
    if (!contentMgr)
    {
        return QJsonObject{{"ok", false}, {"error", "DzContentMgr unavailable"}};
    }
    const QString query = params.value("query").toString("Genesis 9").trimmed().toLower();
    const int limit = params.value("limit").toInt(25);
    QJsonArray results;
    QSet<QString> seenPaths;

    const int nDirs = contentMgr->getNumContentDirectories();
    for (int i = 0; i < nDirs && results.size() < limit; ++i)
    {
        const QString basePath = contentMgr->getContentDirectoryPath(i);
        const QStringList roots{
            basePath + "/People/Genesis 9/Characters",
            basePath + "/People/Genesis 9",
            basePath + "/People/Genesis 8 Female/Characters",
            basePath + "/People/Genesis 8 Female",
            basePath + "/People/Genesis 8 Male/Characters",
            basePath + "/People/Genesis 8 Male",
            basePath + "/People"
        };
        for (const QString& root : roots)
        {
            collectDufFiles(root, query, results, seenPaths, limit, 0);
            if (results.size() >= limit)
            {
                break;
            }
        }
    }
    return QJsonObject{{"ok", true}, {"models", results}};
}

QJsonObject DazSceneBridge::handleSelectOrLoadModel(const QJsonObject& params)
{
    const QString target = params.value("figure_name_or_path").toString().trimmed();
    const bool replaceExisting = params.value("replace_existing").toBool(true);
    if (!target.toLower().endsWith(".duf"))
    {
        if (DzSkeleton* existing = findFigure(target))
        {
            dzScene->selectAllNodes(false);
            existing->select(true);
            return QJsonObject{
                {"ok", true},
                {"actionTaken", "selected_existing"},
                {"figure", QJsonObject{{"name", existing->getName()}, {"label", existing->getLabel()}, {"boneCount", existing->getAllBones().size()}}}
            };
        }
    }

    QString dufPath = target;
    if (!dufPath.toLower().endsWith(".duf") || !QFileInfo::exists(dufPath))
    {
        // Search Content Library for a matching character .duf preset
        const QString searchQuery = target.isEmpty() ? QStringLiteral("Genesis 9") : target;
        const QJsonObject searchRes = handleListContentModels(QJsonObject{{"query", searchQuery}, {"limit", 10}});
        const QJsonArray models = searchRes.value("models").toArray();
        if (!models.isEmpty())
        {
            dufPath = models.at(0).toObject().value("path").toString();
        }
        else if (!target.isEmpty())
        {
            const QJsonObject g9Res = handleListContentModels(QJsonObject{{"query", "Genesis 9"}, {"limit", 5}});
            const QJsonArray g9Models = g9Res.value("models").toArray();
            if (!g9Models.isEmpty())
            {
                dufPath = g9Models.at(0).toObject().value("path").toString();
            }
        }
    }

    if (!dufPath.toLower().endsWith(".duf") || !QFileInfo::exists(dufPath))
    {
        return QJsonObject{{"ok", false}, {"error", QString("Character .duf file not found for: %1").arg(target)}};
    }

    if (replaceExisting && dzScene)
    {
        QList<DzSkeleton*> toRemove;
        const int nNodes = dzScene->getNumNodes();
        for (int i = 0; i < nNodes; ++i)
        {
            if (auto* skel = qobject_cast<DzSkeleton*>(dzScene->getNode(i)))
            {
                if (qobject_cast<DzSkeleton*>(skel->getNodeParent()) == nullptr)
                {
                    toRemove.append(skel);
                }
            }
        }
        for (DzSkeleton* oldSkel : toRemove)
        {
            dzScene->removeNode(oldSkel);
        }
        if (!toRemove.isEmpty())
        {
            dzScene->update();
        }
    }

    const int beforeCount = dzScene ? dzScene->getNumNodes() : 0;
    const bool opened = dzApp->getContentMgr()->openFile(dufPath, true);
    if (dzScene)
    {
        dzScene->update();
    }

    DzSkeleton* loadedSkel = nullptr;
    int bestBoneCount = -1;
    if (dzScene)
    {
        const int afterCount = dzScene->getNumNodes();
        for (int i = beforeCount; i < afterCount; ++i)
        {
            if (auto* skel = qobject_cast<DzSkeleton*>(dzScene->getNode(i)))
            {
                const int bones = skel->getAllBones().size();
                if (isPrimaryBodyFigure(skel) && bones > bestBoneCount)
                {
                    loadedSkel = skel;
                    bestBoneCount = bones;
                }
            }
        }
        if (!loadedSkel)
        {
            for (int i = afterCount - 1; i >= 0; --i)
            {
                if (auto* skel = qobject_cast<DzSkeleton*>(dzScene->getNode(i)))
                {
                    const int bones = skel->getAllBones().size();
                    if (bones > bestBoneCount)
                    {
                        loadedSkel = skel;
                        bestBoneCount = bones;
                    }
                }
            }
        }
    }

    if (!opened || !loadedSkel)
    {
        return QJsonObject{
            {"ok", false},
            {"error", QString("Opened '%1', but no figure (DzSkeleton) exists in the scene. Choose a base character/figure .duf from list_content_models.").arg(dufPath)}
        };
    }

    dzScene->selectAllNodes(false);
    loadedSkel->select(true);
    return QJsonObject{
        {"ok", true},
        {"actionTaken", "loaded_duf"},
        {"loadedPath", dufPath},
        {"figure", QJsonObject{{"name", loadedSkel->getName()}, {"label", loadedSkel->getLabel()}, {"boneCount", loadedSkel->getAllBones().size()}}}
    };
}

QJsonObject DazSceneBridge::handleGetFigureSkeleton(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    if (!skel)
    {
        return QJsonObject{{"ok", false}, {"error", "No figure found in scene."}};
    }
    QJsonObject boneData;
    const DzBoneList bones = skel->getAllBones();
    for (DzBone* b : bones)
    {
        if (!b) continue;
        boneData[b->getName()] = QJsonObject{
            {"x", std::round(b->getXRotControl()->getValue() * 1000.0) / 1000.0},
            {"y", std::round(b->getYRotControl()->getValue() * 1000.0) / 1000.0},
            {"z", std::round(b->getZRotControl()->getValue() * 1000.0) / 1000.0}
        };
    }
    return QJsonObject{
        {"ok", true},
        {"figure", QJsonObject{{"name", skel->getName()}, {"label", skel->getLabel()}}},
        {"bones", boneData}
    };
}

QJsonObject DazSceneBridge::handleGetJointPositions(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    if (!skel)
    {
        return QJsonObject{{"ok", false}, {"error", "No figure found in scene."}};
    }

    QStringList requested;
    const QJsonArray reqArr = params.value("bones").toArray();
    for (const QJsonValue& v : reqArr)
    {
        requested.append(v.toString());
    }
    if (requested.isEmpty())
    {
        requested = QStringList{
            "hip", "pelvis", "spine1", "spine2", "spine3", "spine4",
            "neck1", "neck2", "head",
            "l_shoulder", "l_upperarm", "l_forearm", "l_hand",
            "r_shoulder", "r_upperarm", "r_forearm", "r_hand",
            "l_thigh", "l_shin", "l_foot",
            "r_thigh", "r_shin", "r_foot"
        };
    }

    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    const ViewportCameraProj proj = ViewportCameraProj::fromViewport(vp3d, cam);

    QJsonObject joints;
    for (const QString& bName : requested)
    {
        DzBone* bone = findBone(skel, bName);
        if (!bone)
        {
            continue;
        }

        const DzVec3 wsPos = bone->getWSPos();
        DzFloatProperty* xc = bone->getXRotControl();
        DzFloatProperty* yc = bone->getYRotControl();
        DzFloatProperty* zc = bone->getZRotControl();

        QJsonValue screenVal = QJsonValue::Null;
        double u = 0.0;
        double v = 0.0;
        double depthCm = 0.0;
        if (proj.projectPoint(wsPos, u, v, depthCm))
        {
            QJsonArray sc;
            sc.append(std::round(u * 10000.0) / 10000.0);
            sc.append(std::round(v * 10000.0) / 10000.0);
            screenVal = sc;
        }

        joints[bone->getName()] = QJsonObject{
            {"wsPos", vecToJson(wsPos, 2)},
            {"screenPos", screenVal},
            {"localRot", QJsonObject{
                {"x", std::round(xc->getValue() * 100.0) / 100.0},
                {"y", std::round(yc->getValue() * 100.0) / 100.0},
                {"z", std::round(zc->getValue() * 100.0) / 100.0}
            }},
            {"rotationOrder", bone->getRotationOrder().toString()},
            {"limits", QJsonObject{
                {"x", QJsonArray{std::round(xc->getMin() * 10.0) / 10.0, std::round(xc->getMax() * 10.0) / 10.0}},
                {"y", QJsonArray{std::round(yc->getMin() * 10.0) / 10.0, std::round(yc->getMax() * 10.0) / 10.0}},
                {"z", QJsonArray{std::round(zc->getMin() * 10.0) / 10.0, std::round(zc->getMax() * 10.0) / 10.0}}
            }}
        };
    }

    const QJsonObject poseSummary = computePoseSummary(skel, proj);
    const QJsonObject collision = evaluateBodyCollisions(skel);

    return QJsonObject{
        {"ok", true},
        {"figure", skel->getName()},
        {"poseValid", collision.value("poseValid").toBool(true)},
        {"violations", collision.value("violations").toArray()},
        {"poseSummary", poseSummary},
        {"joints", joints}
    };
}

QJsonObject DazSceneBridge::handlePoseLimbIk(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    if (!skel)
    {
        return QJsonObject{{"ok", false}, {"error", "No figure found in scene."}};
    }

    if (dzUndoStack)
    {
        dzUndoStack->beginHold();
    }

    const QJsonObject res = solveLimbIkInternal(skel, params);

    if (dzUndoStack)
    {
        if (res.value("ok").toBool(false))
        {
            dzUndoStack->accept(QString("Sketch2Pose: Limb IK (%1)").arg(params.value("limb").toString()));
        }
        else
        {
            dzUndoStack->cancel();
        }
    }
    if (dzScene)
    {
        dzScene->update();
    }
    return res;
}

QJsonObject DazSceneBridge::solveLimbIkInternal(DzSkeleton* skel, const QJsonObject& params)
{
    const QString limb = params.value("limb").toString();
    QStringList chain;
    DzBone* clavicle = nullptr;
    bool isArm = false;
    bool isLeft = false;

    if (limb == "left_arm")
    {
        chain = {"l_upperarm", "l_forearm", "l_hand"};
        clavicle = findBone(skel, "l_shoulder");
        isArm = true;
        isLeft = true;
    }
    else if (limb == "right_arm")
    {
        chain = {"r_upperarm", "r_forearm", "r_hand"};
        clavicle = findBone(skel, "r_shoulder");
        isArm = true;
        isLeft = false;
    }
    else if (limb == "left_leg")
    {
        chain = {"l_thigh", "l_shin", "l_foot"};
        isArm = false;
        isLeft = true;
    }
    else if (limb == "right_leg")
    {
        chain = {"r_thigh", "r_shin", "r_foot"};
        isArm = false;
        isLeft = false;
    }
    else
    {
        return QJsonObject{{"ok", false}, {"error", QString("Unknown limb: %1").arg(limb)}};
    }

    DzBone* upper = findBone(skel, chain[0]);
    DzBone* lower = findBone(skel, chain[1]);
    DzBone* end = findBone(skel, chain[2]);
    if (!upper || !lower || !end)
    {
        return QJsonObject{{"ok", false}, {"error", "Limb bones not found on figure."}};
    }

    // Reset limb chain to zero before measuring rest geometry and solving IK
    const bool keepClav = isArm && clavicle
        && (params.value("keep_clavicle").toBool(false) || g_coreFittedSkel.data() == skel);
    if (clavicle && !keepClav)
    {
        clavicle->getXRotControl()->setValue(0.0f);
        clavicle->getYRotControl()->setValue(0.0f);
        clavicle->getZRotControl()->setValue(0.0f);
    }
    upper->getXRotControl()->setValue(0.0f);
    upper->getYRotControl()->setValue(0.0f);
    upper->getZRotControl()->setValue(0.0f);
    lower->getXRotControl()->setValue(0.0f);
    lower->getYRotControl()->setValue(0.0f);
    lower->getZRotControl()->setValue(0.0f);
    skel->update();

    DzVec3 targetPos(0, 0, 0);
    bool hasScreenRay = false;
    bool hasElbowScreenUv = false;
    double targetU = 0.5;
    double targetV = 0.5;
    double elbowU = 0.5;
    double elbowV = 0.5;
    ViewportCameraProj screenProj;
    DzVec3 screenRayUnit(0, 0, -1);
    double screenTDesired = 100.0;

    auto ensureScreenProj = [&]() -> bool {
        if (screenProj.valid)
        {
            return true;
        }
        DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
        DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
        Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
        DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
        screenProj = ViewportCameraProj::fromViewport(vp3d, cam);
        return screenProj.valid;
    };

    const QString relTo = params.value("relative_to").toString();
    const QJsonArray suv = params.value("screen_uv").toArray();
    if (suv.size() == 2)
    {
        if (!ensureScreenProj())
        {
            return QJsonObject{{"ok", false}, {"error", "No active 3D viewport camera for screen_uv."}};
        }

        targetU = suv[0].toDouble();
        targetV = suv[1].toDouble();
        DzBone* depthRef = !relTo.isEmpty() ? findBone(skel, relTo) : nullptr;
        if (!depthRef && isArm && targetV < 0.45)
        {
            depthRef = findBone(skel, "head");
        }
        if (!depthRef)
        {
            depthRef = upper;
        }
        const double refDepth = std::max(
            10.0,
            static_cast<double>((depthRef->getWSPos() - screenProj.camPos).dot(screenProj.camFwd))
        );
        const double depthOffset = params.value("depth_offset_cm").toDouble(0.0);
        const double targetDepth = std::max(10.0, refDepth - depthOffset);

        targetPos = screenProj.unprojectScreenUv(targetU, targetV, targetDepth);
        screenRayUnit = targetPos - screenProj.camPos;
        if (screenRayUnit.length() > 1e-4f)
        {
            screenTDesired = screenRayUnit.length();
            screenRayUnit.normalize();
            hasScreenRay = true;
        }
    }
    else if (!relTo.isEmpty())
    {
        DzBone* anchor = findBone(skel, relTo);
        if (!anchor)
        {
            return QJsonObject{{"ok", false}, {"error", QString("Anchor bone not found: %1").arg(relTo)}};
        }
        const QJsonArray off = params.value("offset").toArray();
        targetPos = anchor->getWSPos() + DzVec3(
            off.size() > 0 ? off[0].toDouble() : 0.0,
            off.size() > 1 ? off[1].toDouble() : 0.0,
            off.size() > 2 ? off[2].toDouble() : 0.0
        );
    }
    else
    {
        const QJsonArray tp = params.value("target_pos").toArray();
        if (tp.size() != 3)
        {
            return QJsonObject{{"ok", false}, {"error", "Provide target_pos [x,y,z], relative_to + offset, or screen_uv [u,v]."}};
        }
        targetPos = DzVec3(tp[0].toDouble(), tp[1].toDouble(), tp[2].toDouble());
    }

    // Determine torso reference frame for natural clavicle rhythm and default pole vectors
    DzNode* torsoParent = clavicle ? clavicle->getNodeParent() : upper->getNodeParent();
    const DzQuat spineRot = torsoParent ? torsoParent->getWSRot() : skel->getWSRot();
    DzVec3 spineX = spineRot.getXAxis();
    DzVec3 spineY = spineRot.getYAxis();
    DzVec3 spineZ = spineRot.getZAxis();
    spineX.normalize();
    spineY.normalize();
    spineZ.normalize();

    bool clampedAny = false;

    // Build anatomical torso & neck/head keep-out capsules for arm IK collision avoidance
    DzBone* sp2 = findBone(skel, "spine2");
    DzBone* sp4 = findBone(skel, "spine4");
    DzBone* nk1 = findBone(skel, "neck1");
    DzBone* hd = findBone(skel, "head");
    const bool hasTorsoCap = isArm && sp2 && sp4;
    const DzVec3 torsoA = hasTorsoCap ? sp2->getWSPos() : DzVec3(0, 0, 0);
    const DzVec3 torsoB = hasTorsoCap ? sp4->getWSPos() : DzVec3(0, 0, 0);
    const double torsoRad = 15.5;
    const bool hasHeadCap = isArm && nk1 && hd;
    const DzVec3 headA = hasHeadCap ? nk1->getWSPos() : DzVec3(0, 0, 0);
    const DzVec3 headB = hasHeadCap ? (hd->getWSPos() + DzVec3(0.0f, 10.0f, 0.0f)) : DzVec3(0, 0, 0);
    const double headRad = 13.0;

    auto bodyPenetrationCost = [&](const DzVec3& pt) -> double {
        double pen = 0.0;
        if (hasTorsoCap)
        {
            const double d = pointSegmentDist(pt, torsoA, torsoB);
            if (d < torsoRad)
            {
                const double p = torsoRad - d;
                pen += p * p;
            }
        }
        if (hasHeadCap)
        {
            const double d = pointSegmentDist(pt, headA, headB);
            if (d < headRad)
            {
                const double p = headRad - d;
                pen += p * p;
            }
        }
        return pen * 220.0;
    };

    auto bodySegmentPenetrationCost = [&](const DzVec3& a, const DzVec3& b) -> double {
        double total = 0.0;
        for (int k = 1; k <= 5; ++k)
        {
            const float t = static_cast<float>(k) / 5.0f;
            const DzVec3 pt = a + (b - a) * t;
            total += bodyPenetrationCost(pt);
        }
        return total;
    };

    if (isArm)
    {
        auto pushOutOfCapsule = [&](const DzVec3& capA, const DzVec3& capB, double rad) {
            DzVec3 nearest(0, 0, 0);
            const double d = pointSegmentDist(targetPos, capA, capB, &nearest);
            if (d < rad)
            {
                DzVec3 pushDir = targetPos - nearest;
                if (pushDir.length() < 1e-3f)
                {
                    pushDir = (isLeft ? spineX : (DzVec3(0, 0, 0) - spineX)) + spineZ * 0.5f;
                }
                pushDir.normalize();
                targetPos = nearest + pushDir * static_cast<float>(rad);
            }
        };
        if (hasTorsoCap)
        {
            pushOutOfCapsule(torsoA, torsoB, torsoRad);
        }
        if (hasHeadCap)
        {
            pushOutOfCapsule(headA, headB, headRad);
        }
    }

    // 1. Automatic scapulohumeral clavicle elevation/protraction for arms
    if (isArm && clavicle && !keepClav)
    {
        const DzVec3 relClav = targetPos - clavicle->getWSPos();
        if (relClav.length() > 1.0f)
        {
            const double localUp = relClav.dot(spineY);
            const double localFwd = relClav.dot(spineZ);
            const double localOut = relClav.dot(spineX) * (isLeft ? 1.0 : -1.0);
            const double horiz = std::sqrt(
                localFwd * localFwd + std::max(0.0, localOut) * std::max(0.0, localOut)
            );
            const double elevDeg = qRadiansToDegrees(std::atan2(localUp, std::max(5.0, horiz)));

            double shrugMag = 0.0;
            if (elevDeg > -20.0)
            {
                shrugMag = std::clamp((elevDeg + 20.0) * 0.42, 0.0, 46.0);
            }
            else
            {
                shrugMag = std::clamp((elevDeg + 20.0) * 0.12, -6.0, 0.0);
            }

            const double fwdDeg = qRadiansToDegrees(
                std::atan2(localFwd, std::max(10.0, std::abs(localOut) + std::abs(localUp) * 0.5))
            );
            const double protractMag = std::clamp(fwdDeg * 0.25, -14.0, 18.0);

            // Genesis 9 clavicle signs: l_shoulder (+Z shrug up, -Y forward); r_shoulder (-Z shrug up, +Y forward)
            const float clavZ = static_cast<float>(isLeft ? shrugMag : -shrugMag);
            const float clavY = static_cast<float>(isLeft ? -protractMag : protractMag);
            clavicle->getZRotControl()->setValue(clavZ);
            clavicle->getYRotControl()->setValue(clavY);
            if (clampBoneRotationsToLimits(clavicle, true))
            {
                clampedAny = true;
            }
            skel->update();
        }
    }

    // 2. Measure exact segment lengths after clavicle positioning (upper and lower still at 0,0,0)
    const DzVec3 p0 = upper->getWSPos();
    const DzVec3 p1Rest = lower->getWSPos();
    const DzVec3 p2Rest = end->getWSPos();
    const double L1 = (p1Rest - p0).length();
    const double L2 = (p2Rest - p1Rest).length();
    const double minDist = std::abs(L1 - L2) + 0.5;
    const double maxDist = (L1 + L2) - 0.5;

    // Analytic two-bone depth solve: with shoulder known in 3D and the elbow/wrist 2D rays, bone lengths fix both
    // depths up to a near/far choice per segment. This replaces guessing depth_offset_cm.
    bool analyticOk = false;
    DzVec3 analyticElbow(0, 0, 0);
    QJsonObject depthInfo;
    {
        const QJsonArray euvA = params.contains("elbow_screen_uv")
            ? params.value("elbow_screen_uv").toArray()
            : params.value("knee_screen_uv").toArray();
        if (hasScreenRay && euvA.size() == 2 && params.value("auto_depth").toBool(true) && ensureScreenProj())
        {
            const DzVec3 camP = screenProj.camPos;
            DzVec3 re = screenProj.unprojectScreenUv(euvA[0].toDouble(), euvA[1].toDouble(), 100.0) - camP;
            re.normalize();
            const DzVec3 rw = screenRayUnit;

            auto raySphere = [](const DzVec3& o, const DzVec3& d, const DzVec3& c, double R, double* t) -> int {
                const DzVec3 oc = c - o;
                const double b = d.dot(oc);
                const double cc = vecLenSq(oc) - R * R;
                const double disc = b * b - cc;
                if (disc < 0.0)
                {
                    t[0] = b;
                    return 1;
                }
                const double s = std::sqrt(disc);
                t[0] = b - s;
                t[1] = b + s;
                return 2;
            };
            auto unit = [](DzVec3 v) -> DzVec3 {
                if (v.length() > 1e-6f)
                {
                    v.normalize();
                }
                return v;
            };

            struct Cand
            {
                DzVec3 e;
                DzVec3 w;
                double tw;
                double score;
                double elbowRel;
                double handRel;
            };
            std::vector<Cand> cands;
            bool infeasibleReach = false;
            const DzVec3 outwardA = isLeft ? spineX : (DzVec3(0, 0, 0) - spineX);

            double te[2] = {0.0, 0.0};
            const int ne = raySphere(camP, re, p0, L1, te);
            if (ne == 1)
            {
                infeasibleReach = true;
            }
            for (int i = 0; i < ne; ++i)
            {
                if (te[i] < 5.0)
                {
                    continue;
                }
                DzVec3 E = camP + re * static_cast<float>(te[i]);
                if (ne == 1)
                {
                    E = p0 + unit(E - p0) * static_cast<float>(L1);
                }
                double tw[2] = {0.0, 0.0};
                const int nw = raySphere(camP, rw, E, L2, tw);
                if (nw == 1)
                {
                    infeasibleReach = true;
                }
                for (int j = 0; j < nw; ++j)
                {
                    if (tw[j] < 5.0)
                    {
                        continue;
                    }
                    DzVec3 W = camP + rw * static_cast<float>(tw[j]);
                    if (nw == 1)
                    {
                        W = E + unit(W - E) * static_cast<float>(L2);
                    }

                    DzVec3 nat;
                    if (isArm)
                    {
                        const double relUpW = (W - p0).dot(spineY);
                        nat = (relUpW > 5.0)
                            ? (outwardA * 0.85f + spineZ * 0.25f - spineY * 0.20f)
                            : (outwardA * 0.60f - spineY * 0.50f - spineZ * 0.60f);
                    }
                    else
                    {
                        nat = spineZ + spineY * 0.1f;
                    }
                    const DzVec3 wd = unit(W - p0);
                    const DzVec3 ed = E - p0;
                    const DzVec3 perp = ed - wd * ed.dot(wd);
                    const double natScore = perp.length() > 1e-3f ? unit(perp).dot(unit(nat)) : 0.0;
                    Cand cd;
                    cd.e = E;
                    cd.w = W;
                    cd.tw = tw[j];
                    cd.elbowRel = (E - p0).dot(screenProj.camFwd);
                    cd.handRel = (W - E).dot(screenProj.camFwd);
                    double score = 30.0 * natScore - bodySegmentPenetrationCost(p0, E) - bodySegmentPenetrationCost(E, W);
                    if (params.contains("elbow_toward_camera"))
                    {
                        if ((cd.elbowRel < 0.0) == params.value("elbow_toward_camera").toBool())
                        {
                            score += 1000.0;
                        }
                    }
                    if (params.contains("knee_toward_camera"))
                    {
                        if ((cd.elbowRel < 0.0) == params.value("knee_toward_camera").toBool())
                        {
                            score += 1000.0;
                        }
                    }
                    if (params.contains("hand_toward_camera"))
                    {
                        if ((cd.handRel < 0.0) == params.value("hand_toward_camera").toBool())
                        {
                            score += 1000.0;
                        }
                    }
                    if (params.contains("foot_toward_camera"))
                    {
                        if ((cd.handRel < 0.0) == params.value("foot_toward_camera").toBool())
                        {
                            score += 1000.0;
                        }
                    }
                    cd.score = score;
                    cands.push_back(cd);
                }
            }

            if (!cands.empty())
            {
                int chosen = 0;
                const int forced = params.value("depth_solution").toInt(-1);
                if (forced >= 0 && forced < static_cast<int>(cands.size()))
                {
                    chosen = forced;
                }
                else
                {
                    for (int i = 1; i < static_cast<int>(cands.size()); ++i)
                    {
                        if (cands[static_cast<size_t>(i)].score > cands[static_cast<size_t>(chosen)].score)
                        {
                            chosen = i;
                        }
                    }
                }
                QJsonArray candJson;
                for (int i = 0; i < static_cast<int>(cands.size()); ++i)
                {
                    const Cand& cd = cands[static_cast<size_t>(i)];
                    candJson.append(QJsonObject{
                        {"index", i},
                        {"elbow", cd.elbowRel < 0.0 ? "toward_camera" : "away_from_camera"},
                        {"hand_relative_to_elbow", cd.handRel < 0.0 ? "toward_camera" : "away_from_camera"},
                        {"elbowDepthRelStartCm", std::round(cd.elbowRel * 10.0) / 10.0},
                        {"handDepthRelElbowCm", std::round(cd.handRel * 10.0) / 10.0},
                        {"score", std::round(cd.score * 10.0) / 10.0}
                    });
                }
                const Cand& pick = cands[static_cast<size_t>(chosen)];
                targetPos = pick.w;
                screenTDesired = pick.tw;
                analyticElbow = pick.e;
                analyticOk = true;
                depthInfo = QJsonObject{
                    {"mode", "analytic_two_bone"},
                    {"chosen", chosen},
                    {"candidates", candJson},
                        {"hint", "If the limb looks mirrored in depth, re-call with elbow_toward_camera / hand_toward_camera (true/false) or depth_solution=<index>."}
                };
                if (infeasibleReach)
                {
                    depthInfo["warning"] = "The elbow or wrist target is farther from its parent joint than the bone length allows at the fitted camera scale. Re-check the shoulder/elbow/wrist keypoints (a hidden shoulder is often misplaced), or the camera distance.";
                }
            }
        }
    }

    // If target came from 2D screen_uv and lies outside reach sphere purely due to estimated depth,
    // slide targetPos along the exact same camera ray onto the reach sphere so screenPos [u,v] stays exact!
    if (!analyticOk && hasScreenRay && (targetPos - p0).length() > maxDist)
    {
        const double tClosest = static_cast<double>((p0 - screenProj.camPos).dot(screenRayUnit));
        const DzVec3 closestPt = screenProj.camPos + screenRayUnit * static_cast<float>(tClosest);
        const double perpSq = vecLenSq(closestPt - p0);
        const double rSq = maxDist * maxDist;
        if (perpSq <= rSq)
        {
            const double halfChord = std::sqrt(std::max(0.0, rSq - perpSq));
            const double tLo = std::max(5.0, tClosest - halfChord);
            const double tHi = std::max(tLo, tClosest + halfChord);
            const double tClamped = std::clamp(screenTDesired, tLo, tHi);
            targetPos = screenProj.camPos + screenRayUnit * static_cast<float>(tClamped);
        }
        else if (tClosest > 5.0)
        {
            targetPos = closestPt;
        }
    }

    // 3. Derive pole vector: prefer 2D elbow_screen_uv / knee_screen_uv when provided, then explicit pole_dir, else anatomical default
    const QJsonArray euv = params.contains("elbow_screen_uv")
        ? params.value("elbow_screen_uv").toArray()
        : params.value("knee_screen_uv").toArray();
    const QJsonArray pa = params.value("pole_dir").toArray();
    DzVec3 poleDir(0, 0, 0);
    if (euv.size() == 2 && ensureScreenProj())
    {
        hasElbowScreenUv = true;
        elbowU = euv[0].toDouble();
        elbowV = euv[1].toDouble();
        const double elbowBaseDepth = std::max(
            10.0,
            static_cast<double>((p0 - screenProj.camPos).dot(screenProj.camFwd))
        );
        const double elbowDepthOffset = params.value("elbow_depth_offset_cm").toDouble(0.0);
        const DzVec3 elbowRayPt = screenProj.unprojectScreenUv(
            elbowU,
            elbowV,
            std::max(10.0, elbowBaseDepth - elbowDepthOffset)
        );
        poleDir = elbowRayPt - p0;
    }
    if (analyticOk)
    {
        poleDir = analyticElbow - p0;
    }
    if (poleDir.length() < 1e-4f && pa.size() >= 3)
    {
        poleDir = DzVec3(pa[0].toDouble(), pa[1].toDouble(), pa[2].toDouble());
    }
    if (poleDir.length() < 1e-4f)
    {
        if (!isArm)
        {
            // Knees bend forward (+Z in torso space)
            poleDir = spineZ + spineY * 0.1f;
        }
        else
        {
            const DzVec3 outward = isLeft ? spineX : (DzVec3(0, 0, 0) - spineX);
            const double relUp = (targetPos - p0).dot(spineY);
            if (relUp > 5.0)
            {
                // Raised/overhead arm: elbow points outward and slightly forward/down
                poleDir = outward * 0.85f + spineZ * 0.25f - spineY * 0.20f;
            }
            else
            {
                // Mid/low arm: elbow points outward, down, and back
                poleDir = outward * 0.60f - spineY * 0.50f - spineZ * 0.60f;
            }
        }
    }
    poleDir.normalize();

    DzVec3 uRestDir = p1Rest - p0;
    if (uRestDir.length() < 1e-4f)
    {
        uRestDir = DzVec3(isLeft ? 1.0f : -1.0f, -1.0f, 0.0f);
    }
    uRestDir.normalize();
    const DzQuat uRestRot = upper->getWSRot();

    const DzVec3 toTarget = targetPos - p0;
    const double dist = toTarget.length();
    const double d = std::clamp(dist, minDist, maxDist);
    DzVec3 dirT = dist > 1e-4 ? toTarget : uRestDir;
    dirT.normalize();

    double cosA = (L1 * L1 + d * d - L2 * L2) / std::max(1e-4, 2.0 * L1 * d);
    cosA = std::clamp(cosA, -1.0, 1.0);
    const double sinA = std::sqrt(std::max(0.0, 1.0 - cosA * cosA));

    DzVec3 bendDir = poleDir - dirT * poleDir.dot(dirT);
    if (bendDir.length() < 1e-4f)
    {
        bendDir = spineY - dirT * spineY.dot(dirT);
        if (bendDir.length() < 1e-4f)
        {
            bendDir = spineX - dirT * spineX.dot(dirT);
        }
    }
    bendDir.normalize();

    const DzVec3 desiredElbow = p0 + dirT * static_cast<float>(L1 * cosA) + bendDir * static_cast<float>(L1 * sinA);
    DzVec3 d1 = desiredElbow - p0;
    d1.normalize();

    // 4. Solve lower bone's 1-DOF hinge control (forearm Y, shin X) by exact 1D bisection so ||end - p0|| == d
    //    This automatically accounts for Genesis 9's ~13.9 deg A-pose elbow pre-bend and live joint limits!
    DzFloatProperty* hingeCtrl = isArm ? lower->getYRotControl() : lower->getXRotControl();
    if (isArm && (hingeCtrl->getMax() - hingeCtrl->getMin()) < 5.0f)
    {
        DzFloatProperty* zc = lower->getZRotControl();
        if ((zc->getMax() - zc->getMin()) > (hingeCtrl->getMax() - hingeCtrl->getMin()))
        {
            hingeCtrl = zc;
        }
    }

    {
        float hLo = hingeCtrl->getMin();
        float hHi = hingeCtrl->getMax();
        if (hLo >= hHi)
        {
            hLo = -145.0f;
            hHi = 145.0f;
        }
        hingeCtrl->setValue(hLo);
        updateLimbChain(skel, clavicle, upper, lower, end, true);
        const double dAtLo = (end->getWSPos() - p0).length();

        hingeCtrl->setValue(hHi);
        updateLimbChain(skel, clavicle, upper, lower, end, true);
        const double dAtHi = (end->getWSPos() - p0).length();

        float extVal = (dAtLo >= dAtHi) ? hLo : hHi;
        float flexVal = (dAtLo >= dAtHi) ? hHi : hLo;
        const double extDist = std::max(dAtLo, dAtHi);
        const double flexDist = std::min(dAtLo, dAtHi);

        if (d >= extDist)
        {
            hingeCtrl->setValue(extVal);
        }
        else if (d <= flexDist)
        {
            hingeCtrl->setValue(flexVal);
        }
        else
        {
            for (int iter = 0; iter < 14; ++iter)
            {
                const float mid = 0.5f * (extVal + flexVal);
                hingeCtrl->setValue(mid);
                updateLimbChain(skel, clavicle, upper, lower, end, false);
                const double dMid = (end->getWSPos() - p0).length();
                if (dMid > d)
                {
                    extVal = mid;
                }
                else
                {
                    flexVal = mid;
                }
            }
            hingeCtrl->setValue(0.5f * (extVal + flexVal));
        }
        if (clampBoneRotationsToLimits(lower, true))
        {
            clampedAny = true;
        }
        updateLimbChain(skel, clavicle, upper, lower, end, true);
    }

    // 5. Aim upper bone toward desiredElbow (d1), then roll upper bone around d1 so hinged end hits targetPos
    DzVec3 currElbowDir = lower->getWSPos() - p0;
    if (currElbowDir.length() < 1e-4f)
    {
        currElbowDir = uRestDir;
    }
    currElbowDir.normalize();
    const DzQuat qAim = currElbowDir.getRotationTo(d1);

    applyDsonWorldDeltaBestCandidate(
        skel, clavicle, upper, lower, end,
        p0, uRestRot, qAim, d1, nullptr, nullptr, false
    );

    DzVec3 actualAxis = lower->getWSPos() - p0;
    if (actualAxis.length() > 1e-4f)
    {
        actualAxis.normalize();
        const DzVec3 vCurr = end->getWSPos() - p0;
        const DzVec3 vGoal = targetPos - p0;
        DzVec3 vCurrPerp = vCurr - actualAxis * vCurr.dot(actualAxis);
        DzVec3 vGoalPerp = vGoal - actualAxis * vGoal.dot(actualAxis);
        if (vCurrPerp.length() > 1e-3f && vGoalPerp.length() > 1e-3f)
        {
            vCurrPerp.normalize();
            vGoalPerp.normalize();
            const DzQuat qRoll = vCurrPerp.getRotationTo(vGoalPerp);

            // Evaluate both composition orders (qRoll * qAim and qAim * qRoll) with limits enforced
            const DzQuat rollCombos[2] = {
                qRoll * qAim,
                qAim * qRoll
            };
            double bestComboErr = 1e18;
            DzVec3 bestComboDeg(
                upper->getXRotControl()->getValue(),
                upper->getYRotControl()->getValue(),
                upper->getZRotControl()->getValue()
            );
            for (int rc = 0; rc < 2; ++rc)
            {
                applyDsonWorldDeltaBestCandidate(
                    skel, clavicle, upper, lower, end,
                    p0, uRestRot, rollCombos[rc], d1, &targetPos, &desiredElbow, true
                );
                const double errSq = vecLenSq(end->getWSPos() - targetPos)
                    + 0.15 * vecLenSq(lower->getWSPos() - desiredElbow);
                if (errSq < bestComboErr)
                {
                    bestComboErr = errSq;
                    bestComboDeg = DzVec3(
                        upper->getXRotControl()->getValue(),
                        upper->getYRotControl()->getValue(),
                        upper->getZRotControl()->getValue()
                    );
                }
            }
            upper->getXRotControl()->setValue(bestComboDeg.m_x);
            upper->getYRotControl()->setValue(bestComboDeg.m_y);
            upper->getZRotControl()->setValue(bestComboDeg.m_z);
        }
    }

    if (clampBoneRotationsToLimits(upper, true))
    {
        clampedAny = true;
    }
    skel->update();

    // 6. Fast closed-loop coordinate polish over DAZ's live clamped controls
    //    Compensates smoothly if any joint channel saturated against a DSON limit.
    {
        QList<DzFloatProperty*> dofs;
        if (isArm && clavicle)
        {
            dofs.append(clavicle->getZRotControl());
            dofs.append(clavicle->getYRotControl());
        }
        dofs.append(upper->getXRotControl());
        dofs.append(upper->getYRotControl());
        dofs.append(upper->getZRotControl());
        dofs.append(hingeCtrl);

        DzBone* tipCheckBone = isArm
            ? findBone(skel, isLeft ? QStringLiteral("l_mid3") : QStringLiteral("r_mid3"))
            : nullptr;
        DzBone* thumbCheckBone = isArm
            ? findBone(skel, isLeft ? QStringLiteral("l_thumb3") : QStringLiteral("r_thumb3"))
            : nullptr;

        auto evalCost = [&]() -> double {
            const DzVec3 endPos = end->getWSPos();
            const DzVec3 eDiff = endPos - targetPos;
            const DzVec3 lDiff = lower->getWSPos() - desiredElbow;
            double cost = vecLenSq(eDiff) + 0.05 * vecLenSq(lDiff);
            if (hasScreenRay && screenProj.valid)
            {
                double eu = 0.0;
                double ev = 0.0;
                double ed = 0.0;
                if (screenProj.projectPoint(endPos, eu, ev, ed))
                {
                    const double du = (eu - targetU) * 120.0;
                    const double dv = (ev - targetV) * 120.0;
                    double screenCost = (du * du + dv * dv) + 0.02 * vecLenSq(eDiff);
                    if (hasElbowScreenUv)
                    {
                        double lu = 0.0;
                        double lv = 0.0;
                        double ld = 0.0;
                        if (screenProj.projectPoint(lower->getWSPos(), lu, lv, ld))
                        {
                            const double ldu = (lu - elbowU) * 120.0;
                            const double ldv = (lv - elbowV) * 120.0;
                            screenCost += 1.10 * (ldu * ldu + ldv * ldv);
                        }
                    }
                    cost = screenCost;
                }
            }
            if (screenProj.valid && params.contains("elbow_toward_camera"))
            {
                const bool wantToward = params.value("elbow_toward_camera").toBool();
                const double elbowCamDot = (lower->getWSPos() - p0).dot(screenProj.camFwd);
                if ((elbowCamDot < 0.0) != wantToward)
                {
                    const double wrongSide = std::abs(elbowCamDot) + 2.0;
                    cost += 35.0 * wrongSide * wrongSide;
                }
            }
            if (screenProj.valid && params.contains("knee_toward_camera"))
            {
                const bool wantToward = params.value("knee_toward_camera").toBool();
                const double kneeCamDot = (lower->getWSPos() - p0).dot(screenProj.camFwd);
                if ((kneeCamDot < 0.0) != wantToward)
                {
                    const double wrongSide = std::abs(kneeCamDot) + 2.0;
                    cost += 35.0 * wrongSide * wrongSide;
                }
            }
            if (screenProj.valid && params.contains("hand_toward_camera"))
            {
                const bool wantHandToward = params.value("hand_toward_camera").toBool();
                const double handCamDot = (endPos - lower->getWSPos()).dot(screenProj.camFwd);
                if ((handCamDot < 0.0) != wantHandToward)
                {
                    const double wrongSide = std::abs(handCamDot) + 2.0;
                    cost += 25.0 * wrongSide * wrongSide;
                }
                if (!params.contains("elbow_toward_camera")
                    || params.value("elbow_toward_camera").toBool() == wantHandToward)
                {
                    const double wristShoulderDot = (endPos - p0).dot(screenProj.camFwd);
                    if ((wristShoulderDot < 0.0) != wantHandToward)
                    {
                        const double wrongSide = std::abs(wristShoulderDot) + 2.0;
                        cost += 20.0 * wrongSide * wrongSide;
                    }
                }
            }
            if (screenProj.valid && params.contains("foot_toward_camera"))
            {
                const bool wantFootToward = params.value("foot_toward_camera").toBool();
                const double footCamDot = (endPos - lower->getWSPos()).dot(screenProj.camFwd);
                if ((footCamDot < 0.0) != wantFootToward)
                {
                    const double wrongSide = std::abs(footCamDot) + 2.0;
                    cost += 25.0 * wrongSide * wrongSide;
                }
            }
            if (isArm)
            {
                cost += bodySegmentPenetrationCost(upper->getWSPos(), lower->getWSPos());
                cost += bodySegmentPenetrationCost(lower->getWSPos(), endPos);
                if (tipCheckBone)
                {
                    cost += bodyPenetrationCost(tipCheckBone->getWSPos());
                }
                if (thumbCheckBone)
                {
                    cost += bodyPenetrationCost(thumbCheckBone->getWSPos());
                }
                // Gentle anatomical comfort tie-breaker prevents upperarm.x from wrapping into extreme gimbal corners.
                const double ux = upper->getXRotControl() ? upper->getXRotControl()->getValue() : 0.0;
                const double uy = upper->getYRotControl() ? upper->getYRotControl()->getValue() : 0.0;
                const double uz = upper->getZRotControl() ? upper->getZRotControl()->getValue() : 0.0;
                cost += 0.003 * (ux * ux + uy * uy + uz * uz);
            }
            return cost;
        };

        double bestCost = evalCost();
        if (hasScreenRay && screenProj.valid && bestCost > 25.0)
        {
            DzFloatProperty* uxProp = upper->getXRotControl();
            DzFloatProperty* uyProp = upper->getYRotControl();
            DzFloatProperty* uzProp = upper->getZRotControl();
            const float seedUx = uxProp->getValue();
            const float seedUy = uyProp->getValue();
            const float seedUz = uzProp->getValue();
            const float seedH = hingeCtrl->getValue();
            float bestUx = seedUx;
            float bestUy = seedUy;
            float bestUz = seedUz;
            float bestH = seedH;

            const float uxMin = uxProp->getMin() < uxProp->getMax() ? uxProp->getMin() : -90.0f;
            const float uxMax = uxProp->getMin() < uxProp->getMax() ? uxProp->getMax() : 90.0f;
            const float uyMin = uyProp->getMin() < uyProp->getMax() ? uyProp->getMin() : -90.0f;
            const float uyMax = uyProp->getMin() < uyProp->getMax() ? uyProp->getMax() : 110.0f;
            const float uzMin = uzProp->getMin() < uzProp->getMax() ? uzProp->getMin() : -90.0f;
            const float uzMax = uzProp->getMin() < uzProp->getMax() ? uzProp->getMax() : 90.0f;
            const float hMin = hingeCtrl->getMin() < hingeCtrl->getMax() ? hingeCtrl->getMin() : -140.0f;
            const float hMax = hingeCtrl->getMin() < hingeCtrl->getMax() ? hingeCtrl->getMax() : 140.0f;

            const float uxSamples[3] = {uxMin * 0.6f, 0.0f, uxMax * 0.6f};
            const float hSamples[3] = {
                hMin + 0.25f * (hMax - hMin),
                hMin + 0.55f * (hMax - hMin),
                hMin + 0.85f * (hMax - hMin)
            };
            for (int iy = 0; iy < 5; ++iy)
            {
                const float cy = uyMin + (static_cast<float>(iy) / 4.0f) * (uyMax - uyMin);
                uyProp->setValue(cy);
                for (int iz = 0; iz < 5; ++iz)
                {
                    const float cz = uzMin + (static_cast<float>(iz) / 4.0f) * (uzMax - uzMin);
                    uzProp->setValue(cz);
                    for (int ix = 0; ix < 3; ++ix)
                    {
                        uxProp->setValue(uxSamples[ix]);
                        for (int ih = 0; ih < 3; ++ih)
                        {
                            hingeCtrl->setValue(hSamples[ih]);
                            updateLimbChain(skel, clavicle, upper, lower, end, false);
                            const double c = evalCost();
                            if (c < bestCost)
                            {
                                bestCost = c;
                                bestUx = uxSamples[ix];
                                bestUy = cy;
                                bestUz = cz;
                                bestH = hSamples[ih];
                            }
                        }
                    }
                }
            }
            uxProp->setValue(bestUx);
            uyProp->setValue(bestUy);
            uzProp->setValue(bestUz);
            hingeCtrl->setValue(bestH);
            updateLimbChain(skel, clavicle, upper, lower, end, true);
        }
        const float stepScales[4] = {14.0f, 5.0f, 1.8f, 0.5f};

        for (int s = 0; s < 4; ++s)
        {
            if (vecLenSq(end->getWSPos() - targetPos) < 0.04)
            {
                break;
            }
            const float step = stepScales[s];
            for (int sweep = 0; sweep < 2; ++sweep)
            {
                bool improvedInSweep = false;
                for (DzFloatProperty* prop : dofs)
                {
                    if (!prop)
                    {
                        continue;
                    }
                    const float curVal = prop->getValue();
                    const float minV = prop->getMin();
                    const float maxV = prop->getMax();
                    const bool hasBounds = (minV < maxV);

                    bool accepted = false;
                    for (int dir = 0; dir < 2; ++dir)
                    {
                        float cand = curVal + (dir == 0 ? step : -step);
                        if (hasBounds)
                        {
                            cand = std::clamp(cand, minV, maxV);
                        }
                        if (std::abs(cand - curVal) < 1e-3f)
                        {
                            continue;
                        }
                        prop->setValue(cand);
                        updateLimbChain(skel, clavicle, upper, lower, end, false);
                        const double candCost = evalCost();
                        if (candCost + 1e-4 < bestCost)
                        {
                            bestCost = candCost;
                            improvedInSweep = true;
                            accepted = true;
                            break;
                        }
                    }
                    if (!accepted)
                    {
                        prop->setValue(curVal);
                        updateLimbChain(skel, clavicle, upper, lower, end, false);
                    }
                }
                if (!improvedInSweep)
                {
                    break;
                }
            }
        }
    }

    // 7. Apply wrist/ankle orientation: either from 2D fingertip_screen_uv/toe_screen_uv (or finger_tips_screen_uv.mid) or explicit end_rot
    const QJsonObject fingerTipsObj = params.value("finger_tips_screen_uv").toObject();
    QJsonArray fuv = params.contains("fingertip_screen_uv")
        ? params.value("fingertip_screen_uv").toArray()
        : (params.contains("hand_tip_screen_uv")
            ? params.value("hand_tip_screen_uv").toArray()
            : params.value("toe_screen_uv").toArray());
    if (fuv.size() != 2 && isArm && !fingerTipsObj.isEmpty())
    {
        if (fingerTipsObj.contains("mid"))
        {
            fuv = fingerTipsObj.value("mid").toArray();
        }
        else if (fingerTipsObj.contains("mid_tip"))
        {
            fuv = fingerTipsObj.value("mid_tip").toArray();
        }
    }
    const bool hasTipTarget = (fuv.size() == 2);
    const bool hasPalmHint = (isArm && params.contains("palm_toward_camera"));
    if ((hasTipTarget || hasPalmHint) && ensureScreenProj())
    {
        const double tipU = hasTipTarget ? fuv[0].toDouble() : 0.0;
        const double tipV = hasTipTarget ? fuv[1].toDouble() : 0.0;
        DzBone* tipBone = findBone(
            skel,
            isArm ? (isLeft ? QStringLiteral("l_mid3") : QStringLiteral("r_mid3"))
                  : (isLeft ? QStringLiteral("l_toes") : QStringLiteral("r_toes"))
        );
        if (!tipBone)
        {
            tipBone = end;
        }
        DzBone* idx1Bone = isArm ? findBone(skel, isLeft ? QStringLiteral("l_index1") : QStringLiteral("r_index1")) : nullptr;
        DzBone* pnk1Bone = isArm ? findBone(skel, isLeft ? QStringLiteral("l_pinky1") : QStringLiteral("r_pinky1")) : nullptr;

        QList<DzFloatProperty*> tipDofs;
        if (isArm && lower->getXRotControl())
        {
            tipDofs.append(lower->getXRotControl());
        }
        if (isArm && upper->getXRotControl() && std::abs(hingeCtrl->getValue()) < 45.0f)
        {
            tipDofs.append(upper->getXRotControl());
        }
        if (end->getZRotControl())
        {
            tipDofs.append(end->getZRotControl());
        }
        if (end->getYRotControl())
        {
            tipDofs.append(end->getYRotControl());
        }
        if (end->getXRotControl())
        {
            tipDofs.append(end->getXRotControl());
        }

        struct DigitTarget
        {
            DzBone* bone = nullptr;
            double u = 0.0;
            double v = 0.0;
            double w = 1.0;
        };
        std::vector<DigitTarget> palmDigits;
        if (isArm && !fingerTipsObj.isEmpty())
        {
            const QString sidePfx = isLeft ? QStringLiteral("l_") : QStringLiteral("r_");
            const char* otherDigits[4] = {"thumb", "index", "ring", "pinky"};
            const double digitWeights[4] = {1.15, 0.85, 0.70, 1.05};
            for (int di = 0; di < 4; ++di)
            {
                const QString dName = QString::fromLatin1(otherDigits[di]);
                QJsonArray dArr = fingerTipsObj.value(dName).toArray();
                if (dArr.size() != 2)
                {
                    dArr = fingerTipsObj.value(dName + "_tip").toArray();
                }
                DzBone* dBone = findBone(skel, sidePfx + dName + "3");
                if (dBone && dArr.size() == 2)
                {
                    palmDigits.push_back({dBone, dArr[0].toDouble(), dArr[1].toDouble(), digitWeights[di]});
                }
            }
        }

        auto evalTipCost = [&]() -> double {
            const DzVec3 tipPos = tipBone->getWSPos();
            const DzVec3 wristPos = end->getWSPos();
            double wu = 0.0;
            double wv = 0.0;
            double wd = 0.0;
            if (!screenProj.projectPoint(wristPos, wu, wv, wd))
            {
                return 1e9;
            }
            double tipCost = 0.0;
            if (hasTipTarget)
            {
                double tu = 0.0;
                double tv = 0.0;
                double td = 0.0;
                if (!screenProj.projectPoint(tipPos, tu, tv, td))
                {
                    return 1e9;
                }
                const double reqDx = tipU - wu;
                const double reqDy = tipV - wv;
                const double actDx = tu - wu;
                const double actDy = tv - wv;
                const double reqLen = std::sqrt(reqDx * reqDx + reqDy * reqDy);
                const double actLen = std::sqrt(actDx * actDx + actDy * actDy);
                double dirErr = 2.0;
                if (reqLen > 1e-4 && actLen > 1e-4)
                {
                    const double dot = (reqDx * actDx + reqDy * actDy) / (reqLen * actLen);
                    dirErr = 1.0 - std::clamp(dot, -1.0, 1.0);
                }
                const double posErr = (tu - tipU) * (tu - tipU) + (tv - tipV) * (tv - tipV);
                tipCost += dirErr * 100.0 + posErr * 500.0;
            }
            // Palm plane constraints: thumb and pinky 2D projections lock forearm pronation/supination.
            for (const DigitTarget& dt : palmDigits)
            {
                double du = 0.0;
                double dv = 0.0;
                double dd = 0.0;
                if (!screenProj.projectPoint(dt.bone->getWSPos(), du, dv, dd))
                {
                    continue;
                }
                const double rDx = dt.u - wu;
                const double rDy = dt.v - wv;
                const double aDx = du - wu;
                const double aDy = dv - wv;
                const double rL = std::hypot(rDx, rDy);
                const double aL = std::hypot(aDx, aDy);
                if (rL > 1e-4 && aL > 1e-4)
                {
                    const double dDot = (rDx * aDx + rDy * aDy) / (rL * aL);
                    tipCost += dt.w * 65.0 * (1.0 - std::clamp(dDot, -1.0, 1.0));
                }
                tipCost += dt.w * 280.0 * ((du - dt.u) * (du - dt.u) + (dv - dt.v) * (dv - dt.v));
            }
            if (hasPalmHint && idx1Bone && pnk1Bone)
            {
                const DzVec3 vIdx = idx1Bone->getWSPos() - wristPos;
                const DzVec3 vPnk = pnk1Bone->getWSPos() - wristPos;
                DzVec3 palmN = isLeft ? vPnk.cross(vIdx) : vIdx.cross(vPnk);
                if (palmN.length() > 1e-4f)
                {
                    palmN.normalize();
                    const bool wantPalmToward = params.value("palm_toward_camera").toBool();
                    const double palmCamDot = static_cast<double>(palmN.dot(screenProj.camFwd));
                    // When explicit multi-finger 2D targets are present, treat palm_toward_camera as a soft
                    // tie-breaker so a borderline depth cue never blocks aligning the visible fingertips.
                    const double wrongW = palmDigits.empty() ? 260.0 : 60.0;
                    const double softW = palmDigits.empty() ? 95.0 : 25.0;
                    if ((palmCamDot < 0.0) != wantPalmToward)
                    {
                        const double wrong = std::abs(palmCamDot) + 0.35;
                        tipCost += wrongW * wrong * wrong;
                    }
                    const double desiredDot = wantPalmToward ? -1.0 : 1.0;
                    tipCost += softW * (1.0 - std::clamp(palmCamDot * desiredDot, -1.0, 1.0));
                }
            }
            if (isArm)
            {
                tipCost += 0.25 * bodyPenetrationCost(tipPos);
            }
            else if (params.contains("foot_flat"))
            {
                const bool wantFlat = params.value("foot_flat").toBool();
                const double rollZ = end->getZRotControl() ? static_cast<double>(end->getZRotControl()->getValue()) : 0.0;
                if (wantFlat)
                {
                    // Flat sole: keep toe ~7 cm below ankle in world Y and prevent ankle edge-roll (foot.z).
                    const double dy = static_cast<double>(tipPos.m_y - wristPos.m_y);
                    const double flatErr = dy + 7.0;
                    tipCost += flatErr * flatErr * 14.0 + rollZ * rollZ * 2.5;
                }
                else
                {
                    const double dy = static_cast<double>(tipPos.m_y - wristPos.m_y);
                    if (dy > -9.0)
                    {
                        const double d = dy + 9.0;
                        tipCost += d * d * 15.0;
                    }
                    tipCost += rollZ * rollZ * 1.0;
                }
            }
            return tipCost;
        };

        double bestTipCost = evalTipCost();
        if (isArm && lower->getXRotControl() && (!palmDigits.empty() || hasPalmHint || hasTipTarget))
        {
            DzFloatProperty* twistProp = lower->getXRotControl();
            DzFloatProperty* wristZProp = end->getZRotControl();
            DzFloatProperty* wristYProp = end->getYRotControl();
            const float minT = (twistProp->getMin() < twistProp->getMax()) ? twistProp->getMin() : -90.0f;
            const float maxT = (twistProp->getMin() < twistProp->getMax()) ? twistProp->getMax() : 80.0f;
            const float minZ = (wristZProp && wristZProp->getMin() < wristZProp->getMax()) ? wristZProp->getMin() : -75.0f;
            const float maxZ = (wristZProp && wristZProp->getMin() < wristZProp->getMax()) ? wristZProp->getMax() : 70.0f;
            const float minY = (wristYProp && wristYProp->getMin() < wristYProp->getMax()) ? wristYProp->getMin() : -30.0f;
            const float maxY = (wristYProp && wristYProp->getMin() < wristYProp->getMax()) ? wristYProp->getMax() : 28.0f;

            float bestTwist = twistProp->getValue();
            float bestWz = wristZProp ? wristZProp->getValue() : 0.0f;
            float bestWy = wristYProp ? wristYProp->getValue() : 0.0f;

            const float twistSeeds[5] = {
                minT + 0.05f * (maxT - minT),
                minT + 0.28f * (maxT - minT),
                0.0f,
                minT + 0.72f * (maxT - minT),
                minT + 0.95f * (maxT - minT)
            };
            const float wzSeeds[5] = {
                minZ * 0.85f,
                minZ * 0.42f,
                0.0f,
                maxZ * 0.42f,
                maxZ * 0.85f
            };
            const float wySeeds[3] = {minY * 0.80f, 0.0f, maxY * 0.80f};

            for (int ti = 0; ti < 5; ++ti)
            {
                const float candTwist = std::clamp(twistSeeds[ti], minT, maxT);
                twistProp->setValue(candTwist);
                for (int zi = 0; zi < 5; ++zi)
                {
                    const float candZ = std::clamp(wzSeeds[zi], minZ, maxZ);
                    if (wristZProp)
                    {
                        wristZProp->setValue(candZ);
                    }
                    for (int yi = 0; yi < 3; ++yi)
                    {
                        const float candY = std::clamp(wySeeds[yi], minY, maxY);
                        if (wristYProp)
                        {
                            wristYProp->setValue(candY);
                        }
                        updateLimbChain(skel, clavicle, upper, lower, tipBone, true);
                        const double c = evalTipCost();
                        if (c < bestTipCost)
                        {
                            bestTipCost = c;
                            bestTwist = candTwist;
                            bestWz = candZ;
                            bestWy = candY;
                        }
                    }
                }
            }
            twistProp->setValue(bestTwist);
            if (wristZProp)
            {
                wristZProp->setValue(bestWz);
            }
            if (wristYProp)
            {
                wristYProp->setValue(bestWy);
            }
            updateLimbChain(skel, clavicle, upper, lower, tipBone, true);
        }
        const float tipScales[3] = {18.0f, 6.0f, 2.0f};
        for (int s = 0; s < 3; ++s)
        {
            const float step = tipScales[s];
            for (int sweep = 0; sweep < 2; ++sweep)
            {
                bool improved = false;
                for (DzFloatProperty* prop : tipDofs)
                {
                    const float curVal = prop->getValue();
                    const float minV = prop->getMin();
                    const float maxV = prop->getMax();
                    const bool hasBounds = (minV < maxV);
                    bool accepted = false;
                    for (int dir = 0; dir < 2; ++dir)
                    {
                        float cand = curVal + (dir == 0 ? step : -step);
                        if (hasBounds)
                        {
                            cand = std::clamp(cand, minV, maxV);
                        }
                        if (std::abs(cand - curVal) < 1e-3f)
                        {
                            continue;
                        }
                        prop->setValue(cand);
                        updateLimbChain(skel, clavicle, upper, lower, tipBone, true);
                        const double candCost = evalTipCost();
                        if (candCost + 1e-4 < bestTipCost)
                        {
                            bestTipCost = candCost;
                            improved = true;
                            accepted = true;
                            break;
                        }
                    }
                    if (!accepted)
                    {
                        prop->setValue(curVal);
                        updateLimbChain(skel, clavicle, upper, lower, tipBone, true);
                    }
                }
                if (!improved)
                {
                    break;
                }
            }
        }
    }

    if (params.contains("end_rot") && params.value("end_rot").isObject())
    {
        const QJsonObject er = params.value("end_rot").toObject();
        if (er.contains("x"))
        {
            const float reqTwist = static_cast<float>(er.value("x").toDouble());
            if (isArm && lower->getXRotControl())
            {
                DzFloatProperty* fx = lower->getXRotControl();
                const float fTwist = (fx->getMin() < fx->getMax())
                    ? static_cast<float>(std::clamp(static_cast<double>(reqTwist), fx->getMin(), fx->getMax()))
                    : reqTwist;
                fx->setValue(fTwist);
                end->getXRotControl()->setValue(reqTwist - fTwist);
            }
            else
            {
                end->getXRotControl()->setValue(reqTwist);
            }
        }
        if (er.contains("y"))
        {
            end->getYRotControl()->setValue(static_cast<float>(er.value("y").toDouble()));
        }
        if (er.contains("z"))
        {
            end->getZRotControl()->setValue(static_cast<float>(er.value("z").toDouble()));
        }
        if (clampBoneRotationsToLimits(lower, true))
        {
            clampedAny = true;
        }
        if (clampBoneRotationsToLimits(end, true))
        {
            clampedAny = true;
        }
    }

    skel->update();

    // 8. Optional per-finger 2D tip solving (curl & spread) when finger_tips_screen_uv is provided
    if (isArm && !fingerTipsObj.isEmpty() && ensureScreenProj())
    {
        const char* fNames[5] = {"thumb", "index", "mid", "ring", "pinky"};
        const QString sidePrefix = isLeft ? QStringLiteral("l_") : QStringLiteral("r_");
        for (int fi = 0; fi < 5; ++fi)
        {
            const QString fName = QString::fromLatin1(fNames[fi]);
            QJsonArray ftUv = fingerTipsObj.value(fName).toArray();
            if (ftUv.size() != 2)
            {
                ftUv = fingerTipsObj.value(fName + "_tip").toArray();
            }
            if (ftUv.size() != 2)
            {
                continue;
            }
            const double ftU = ftUv[0].toDouble();
            const double ftV = ftUv[1].toDouble();

            DzBone* seg1 = findBone(skel, sidePrefix + fName + "1");
            DzBone* seg2 = findBone(skel, sidePrefix + fName + "2");
            DzBone* seg3 = findBone(skel, sidePrefix + fName + "3");
            if (!seg1 || !seg3)
            {
                continue;
            }

            QList<DzFloatProperty*> fDofs;
            if (fi == 0)
            {
                if (seg1->getYRotControl()) fDofs.append(seg1->getYRotControl());
                if (seg1->getZRotControl()) fDofs.append(seg1->getZRotControl());
                if (seg1->getXRotControl()) fDofs.append(seg1->getXRotControl());
                if (seg2 && seg2->getYRotControl()) fDofs.append(seg2->getYRotControl());
                if (seg3->getYRotControl()) fDofs.append(seg3->getYRotControl());
            }
            else
            {
                if (seg1->getYRotControl()) fDofs.append(seg1->getYRotControl());
                if (seg1->getZRotControl()) fDofs.append(seg1->getZRotControl());
                if (seg2 && seg2->getZRotControl()) fDofs.append(seg2->getZRotControl());
                if (seg3->getZRotControl()) fDofs.append(seg3->getZRotControl());
            }

            auto evalFingerCost = [&]() -> double {
                double tu = 0.0;
                double tv = 0.0;
                double td = 0.0;
                double bu = 0.0;
                double bv = 0.0;
                double bd = 0.0;
                if (!screenProj.projectPoint(seg3->getWSPos(), tu, tv, td)
                    || !screenProj.projectPoint(seg1->getWSPos(), bu, bv, bd))
                {
                    return 1e9;
                }
                const double reqDx = ftU - bu;
                const double reqDy = ftV - bv;
                const double actDx = tu - bu;
                const double actDy = tv - bv;
                const double reqLen = std::sqrt(reqDx * reqDx + reqDy * reqDy);
                const double actLen = std::sqrt(actDx * actDx + actDy * actDy);
                double dirErr = 2.0;
                if (reqLen > 1e-4 && actLen > 1e-4)
                {
                    const double dot = (reqDx * actDx + reqDy * actDy) / (reqLen * actLen);
                    dirErr = 1.0 - std::clamp(dot, -1.0, 1.0);
                }
                const double posErr = (tu - ftU) * (tu - ftU) + (tv - ftV) * (tv - ftV);
                return dirErr * 100.0 + posErr * 400.0 + bodyPenetrationCost(seg3->getWSPos());
            };

            double bestFCost = evalFingerCost();
            const float fScales[3] = {16.0f, 6.0f, 2.0f};
            for (int s = 0; s < 3; ++s)
            {
                const float step = fScales[s];
                for (int sweep = 0; sweep < 2; ++sweep)
                {
                    bool improved = false;
                    for (DzFloatProperty* prop : fDofs)
                    {
                        const float curVal = prop->getValue();
                        const float minV = prop->getMin();
                        const float maxV = prop->getMax();
                        const bool hasBounds = (minV < maxV);
                        bool accepted = false;
                        for (int dir = 0; dir < 2; ++dir)
                        {
                            float cand = curVal + (dir == 0 ? step : -step);
                            if (hasBounds)
                            {
                                cand = std::clamp(cand, minV, maxV);
                            }
                            if (std::abs(cand - curVal) < 1e-3f)
                            {
                                continue;
                            }
                            prop->setValue(cand);
                            seg1->update();
                            if (seg2)
                            {
                                seg2->update();
                            }
                            seg3->update();
                            const double candCost = evalFingerCost();
                            if (candCost + 1e-4 < bestFCost)
                            {
                                bestFCost = candCost;
                                improved = true;
                                accepted = true;
                                break;
                            }
                        }
                        if (!accepted)
                        {
                            prop->setValue(curVal);
                            seg1->update();
                            if (seg2)
                            {
                                seg2->update();
                            }
                            seg3->update();
                        }
                    }
                    if (!improved)
                    {
                        break;
                    }
                }
            }
        }
        skel->update();
    }

    const DzVec3 actualEnd = end->getWSPos();
    const double endErrorCm = std::round((actualEnd - targetPos).length() * 100.0) / 100.0;
    const double maxReachCm = std::round((L1 + L2) * 100.0) / 100.0;
    const double targetDistCm = std::round((targetPos - upper->getWSPos()).length() * 100.0) / 100.0;

    QJsonObject result{
        {"ok", true},
        {"limb", limb},
        {"reachable", (targetPos - upper->getWSPos()).length() <= (L1 + L2 - 0.5)},
        {"targetDistanceCm", targetDistCm},
        {"maxReachCm", maxReachCm},
        {"endErrorCm", endErrorCm},
        {"clampedToLimits", clampedAny},
        {"actualElbowPos", vecToJson(lower->getWSPos())},
        {"actualEndPos", vecToJson(actualEnd)},
        {"targetPos", vecToJson(targetPos)},
        {"upperRotDeg", boneRotJson(upper)},
        {"lowerRotDeg", boneRotJson(lower)}
    };
    if (ensureScreenProj())
    {
        double lu = 0.0;
        double lv = 0.0;
        double ld = 0.0;
        if (screenProj.projectPoint(lower->getWSPos(), lu, lv, ld))
        {
            result["actualElbowScreenPos"] = QJsonArray{
                std::round(lu * 10000.0) / 10000.0,
                std::round(lv * 10000.0) / 10000.0
            };
        }
        double eu = 0.0;
        double ev = 0.0;
        double ed = 0.0;
        if (screenProj.projectPoint(actualEnd, eu, ev, ed))
        {
            result["actualEndScreenPos"] = QJsonArray{
                std::round(eu * 10000.0) / 10000.0,
                std::round(ev * 10000.0) / 10000.0
            };
        }
    }
    if (!depthInfo.isEmpty())
    {
        result["depthSolution"] = depthInfo;
    }
    if (clavicle)
    {
        result["clavicleRotDeg"] = boneRotJson(clavicle);
    }
    const QJsonObject collision = evaluateBodyCollisions(skel);
    result["poseValid"] = collision.value("poseValid").toBool(true);
    result["violations"] = collision.value("violations").toArray();
    return result;
}

void DazSceneBridge::applyPoseIntentInternal(DzSkeleton* skel, const QJsonObject& intent)
{
    if (!skel || intent.isEmpty())
    {
        return;
    }

    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    const ViewportCameraProj proj = ViewportCameraProj::fromViewport(vp3d, cam);

    // 1. Torso pitch and screen-space lean/tilt across spine1..spine4
    const QString torsoPitchPreset = intent.value("torso_pitch").toString().trimmed().toLower();
    double torsoPitchDeg = intent.value("torso_pitch_deg").toDouble(0.0);
    if (!intent.contains("torso_pitch_deg") && !torsoPitchPreset.isEmpty())
    {
        if (torsoPitchPreset == "arched_back")
        {
            torsoPitchDeg = -18.0;
        }
        else if (torsoPitchPreset == "slightly_arched" || torsoPitchPreset == "chest_lifted")
        {
            torsoPitchDeg = -10.0;
        }
        else if (torsoPitchPreset == "forward_lean")
        {
            torsoPitchDeg = 14.0;
        }
        else if (torsoPitchPreset == "hunched")
        {
            torsoPitchDeg = 28.0;
        }
    }

    const double torsoTiltScreenDeg = intent.value("torso_tilt_on_screen_deg").toDouble(0.0);
    const double torsoTwistDeg = intent.value("torso_twist_deg").toDouble(0.0);

    if (intent.contains("torso_pitch") || intent.contains("torso_pitch_deg")
        || intent.contains("torso_tilt_on_screen_deg") || intent.contains("torso_twist_deg"))
    {
        double spineXTotal = torsoPitchDeg;
        double spineZTotal = 0.0;

        if (std::abs(torsoTiltScreenDeg) > 0.1 && proj.valid)
        {
            DzBone* hip = findBone(skel, "hip");
            const DzQuat hipRot = hip ? hip->getWSRot() : skel->getWSRot();
            DzVec3 figLeft = hipRot.getXAxis();
            DzVec3 figFwd = hipRot.getZAxis();
            figLeft.normalize();
            figFwd.normalize();

            // Project camera-right onto figure's horizontal plane to decompose screen tilt into spine X and Z
            const double compLeft = proj.camRight.dot(figLeft);
            const double compFwd = proj.camRight.dot(figFwd);
            spineXTotal += torsoTiltScreenDeg * compFwd;
            spineZTotal += -torsoTiltScreenDeg * compLeft;
        }
        else
        {
            spineZTotal = -torsoTiltScreenDeg;
        }

        const char* spineNames[4] = {"spine1", "spine2", "spine3", "spine4"};
        const double weights[4] = {0.22, 0.32, 0.28, 0.18};
        for (int i = 0; i < 4; ++i)
        {
            if (DzBone* sb = findBone(skel, spineNames[i]))
            {
                sb->getXRotControl()->setValue(static_cast<float>(spineXTotal * weights[i]));
                sb->getYRotControl()->setValue(static_cast<float>(torsoTwistDeg * weights[i]));
                sb->getZRotControl()->setValue(static_cast<float>(spineZTotal * weights[i]));
                clampBoneRotationsToLimits(sb, true);
            }
        }
        skel->update();
    }

    // 2. Neck & Head 2D-to-3D translation relative to active camera and current chest orientation
    const bool hasHeadIntent = intent.contains("head_facing_on_screen")
        || intent.contains("head_yaw_on_screen_deg")
        || intent.contains("head_pitch_deg")
        || intent.contains("head_pitch")
        || intent.contains("head_tilt_on_screen_deg");

    if (hasHeadIntent)
    {
        DzBone* neck1 = findBone(skel, "neck1");
        DzBone* neck2 = findBone(skel, "neck2");
        DzBone* head = findBone(skel, "head");
        DzBone* spine3 = findBone(skel, "spine3");
        DzBone* spine4 = findBone(skel, "spine4");

        // Zero neck/head first so we measure chest orientation cleanly before splitting turn
        if (neck1)
        {
            neck1->getXRotControl()->setValue(0.0f);
            neck1->getYRotControl()->setValue(0.0f);
            neck1->getZRotControl()->setValue(0.0f);
        }
        if (neck2)
        {
            neck2->getXRotControl()->setValue(0.0f);
            neck2->getYRotControl()->setValue(0.0f);
            neck2->getZRotControl()->setValue(0.0f);
        }
        if (head)
        {
            head->getXRotControl()->setValue(0.0f);
            head->getYRotControl()->setValue(0.0f);
            head->getZRotControl()->setValue(0.0f);
        }
        skel->update();

        double targetHeadYawScreen = intent.value("head_yaw_on_screen_deg").toDouble(0.0);
        const QString hf = intent.value("head_facing_on_screen").toString().trimmed().toLower();
        if (!intent.contains("head_yaw_on_screen_deg") && !hf.isEmpty())
        {
            if (hf == "profile_viewer_left")
            {
                targetHeadYawScreen = -80.0;
            }
            else if (hf == "three_quarter_viewer_left" || hf == "viewer_left")
            {
                targetHeadYawScreen = -45.0;
            }
            else if (hf == "profile_viewer_right")
            {
                targetHeadYawScreen = 80.0;
            }
            else if (hf == "three_quarter_viewer_right" || hf == "viewer_right")
            {
                targetHeadYawScreen = 45.0;
            }
            else if (hf == "away_from_camera" || hf == "back")
            {
                targetHeadYawScreen = 180.0;
            }
        }

        double currentChestYawScreen = 0.0;
        double currentChestPitchDeg = 0.0;
        if (proj.valid)
        {
            DzBone* chestRef = spine4 ? spine4 : (spine3 ? spine3 : findBone(skel, "hip"));
            if (chestRef)
            {
                const DzVec3 towardCam = DzVec3(0.0f, 0.0f, 0.0f) - proj.camFwd;
                DzVec3 cf = chestRef->getWSRot().getZAxis();
                cf.normalize();
                currentChestYawScreen = qRadiansToDegrees(
                    std::atan2(cf.dot(proj.camRight), cf.dot(towardCam))
                );
                currentChestPitchDeg = qRadiansToDegrees(
                    std::asin(std::clamp(static_cast<double>(cf.m_y), -1.0, 1.0))
                );
            }
        }

        double neededYaw = targetHeadYawScreen - currentChestYawScreen;
        while (neededYaw > 180.0)
        {
            neededYaw -= 360.0;
        }
        while (neededYaw < -180.0)
        {
            neededYaw += 360.0;
        }

        // Genesis 9 neck1/neck2/head Y limits are +/-22 deg each (+/-66 deg max).
        // If needed turn exceeds +/-60 deg, add controlled twist to spine3/spine4 as well.
        const double clampedNeckTotal = std::clamp(neededYaw, -66.0, 66.0);
        const double extraSpineTwist = std::clamp(neededYaw - clampedNeckTotal, -20.0, 20.0);
        if (std::abs(extraSpineTwist) > 0.5)
        {
            if (spine3)
            {
                spine3->getYRotControl()->setValue(
                    spine3->getYRotControl()->getValue() + static_cast<float>(extraSpineTwist * 0.55)
                );
                clampBoneRotationsToLimits(spine3, true);
            }
            if (spine4)
            {
                spine4->getYRotControl()->setValue(
                    spine4->getYRotControl()->getValue() + static_cast<float>(extraSpineTwist * 0.45)
                );
                clampBoneRotationsToLimits(spine4, true);
            }
        }

        double targetHeadPitch = intent.value("head_pitch_deg").toDouble(0.0);
        const QString hp = intent.value("head_pitch").toString().trimmed().toLower();
        if (!intent.contains("head_pitch_deg") && !hp.isEmpty())
        {
            if (hp == "looking_up" || hp == "chin_up")
            {
                targetHeadPitch = 16.0;
            }
            else if (hp == "chin_down" || hp == "looking_down")
            {
                targetHeadPitch = -16.0;
            }
        }
        // DSON head/neck: -X lifts chin (+pitch), +X drops chin (-pitch)
        const double neededPitchX = -(targetHeadPitch - currentChestPitchDeg);
        const double headTiltZ = -intent.value("head_tilt_on_screen_deg").toDouble(0.0);

        if (neck1)
        {
            neck1->getXRotControl()->setValue(static_cast<float>(neededPitchX * 0.35));
            neck1->getYRotControl()->setValue(static_cast<float>(clampedNeckTotal * 0.33));
            neck1->getZRotControl()->setValue(static_cast<float>(headTiltZ * 0.45));
            clampBoneRotationsToLimits(neck1, true);
        }
        if (neck2)
        {
            neck2->getXRotControl()->setValue(static_cast<float>(neededPitchX * 0.30));
            neck2->getYRotControl()->setValue(static_cast<float>(clampedNeckTotal * 0.33));
            neck2->getZRotControl()->setValue(static_cast<float>(headTiltZ * 0.25));
            clampBoneRotationsToLimits(neck2, true);
        }
        if (head)
        {
            head->getXRotControl()->setValue(static_cast<float>(neededPitchX * 0.35));
            head->getYRotControl()->setValue(static_cast<float>(clampedNeckTotal * 0.34));
            head->getZRotControl()->setValue(static_cast<float>(headTiltZ * 0.30));
            clampBoneRotationsToLimits(head, true);
        }
        skel->update();
    }
}

QJsonObject DazSceneBridge::handleResetPose(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    if (!skel)
    {
        return QJsonObject{{"ok", false}, {"error", "No figure found in scene."}};
    }
    if (dzUndoStack)
    {
        dzUndoStack->beginHold();
    }
    resetSkeletonPose(skel);
    if (dzUndoStack)
    {
        dzUndoStack->accept("Sketch2Pose: Reset Pose");
    }
    dzScene->update();
    return QJsonObject{{"ok", true}, {"figure", skel->getName()}};
}

QJsonObject DazSceneBridge::handleApplyPose(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    if (!skel)
    {
        return QJsonObject{{"ok", false}, {"error", "No figure found in scene."}};
    }
    if (dzUndoStack)
    {
        dzUndoStack->beginHold();
    }
    if (params.value("reset_first").toBool(false))
    {
        resetSkeletonPose(skel);
    }

    if (params.contains("pose_intent") && params.value("pose_intent").isObject())
    {
        applyPoseIntentInternal(skel, params.value("pose_intent").toObject());
    }

    const QJsonObject rots = params.contains("bone_rotations")
        ? params.value("bone_rotations").toObject()
        : params.value("rotations").toObject();
    QJsonArray missing;
    int applied = 0;
    for (auto it = rots.begin(); it != rots.end(); ++it)
    {
        DzBone* bone = findBone(skel, it.key());
        if (!bone)
        {
            missing.append(it.key());
            continue;
        }
        const QJsonObject vec = it.value().toObject();
        if (vec.contains("x")) bone->getXRotControl()->setValue(static_cast<float>(vec.value("x").toDouble()));
        if (vec.contains("y")) bone->getYRotControl()->setValue(static_cast<float>(vec.value("y").toDouble()));
        if (vec.contains("z")) bone->getZRotControl()->setValue(static_cast<float>(vec.value("z").toDouble()));
        ++applied;
    }

    if (params.contains("hip_translation") && params.value("hip_translation").isObject())
    {
        if (DzBone* hip = findBone(skel, "hip"))
        {
            const QJsonObject tr = params.value("hip_translation").toObject();
            if (tr.contains("x")) hip->getXPosControl()->setValue(static_cast<float>(tr.value("x").toDouble()));
            if (tr.contains("y")) hip->getYPosControl()->setValue(static_cast<float>(tr.value("y").toDouble()));
            if (tr.contains("z")) hip->getZPosControl()->setValue(static_cast<float>(tr.value("z").toDouble()));
        }
    }

    if (dzUndoStack)
    {
        dzUndoStack->accept("Sketch2Pose: Apply Pose");
    }
    dzScene->update();
    const QJsonObject collision = evaluateBodyCollisions(skel);
    return QJsonObject{
        {"ok", true},
        {"figure", skel->getName()},
        {"appliedBones", applied},
        {"missingBones", missing},
        {"poseValid", collision.value("poseValid").toBool(true)},
        {"violations", collision.value("violations").toArray()}
    };
}

QJsonObject DazSceneBridge::handlePoseFigureBatch(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    if (!skel)
    {
        return QJsonObject{{"ok", false}, {"error", "No figure found in scene."}};
    }

    if (dzUndoStack)
    {
        dzUndoStack->beginHold();
    }

    if (params.value("reset_first").toBool(false))
    {
        resetSkeletonPose(skel);
    }

    // 0. Translate optional 2D image pose_intent (torso + neck/head) before explicit bone overrides
    if (params.contains("pose_intent") && params.value("pose_intent").isObject())
    {
        applyPoseIntentInternal(skel, params.value("pose_intent").toObject());
    }

    // 1. Apply all explicit bone rotations (spine, head, pelvis, hands, fingers, etc.)
    const QJsonObject rots = params.contains("bone_rotations")
        ? params.value("bone_rotations").toObject()
        : params.value("rotations").toObject();
    QJsonArray missing;
    int applied = 0;
    for (auto it = rots.begin(); it != rots.end(); ++it)
    {
        DzBone* bone = findBone(skel, it.key());
        if (!bone)
        {
            missing.append(it.key());
            continue;
        }
        const QJsonObject vec = it.value().toObject();
        if (vec.contains("x")) bone->getXRotControl()->setValue(static_cast<float>(vec.value("x").toDouble()));
        if (vec.contains("y")) bone->getYRotControl()->setValue(static_cast<float>(vec.value("y").toDouble()));
        if (vec.contains("z")) bone->getZRotControl()->setValue(static_cast<float>(vec.value("z").toDouble()));
        ++applied;
    }

    // 2. Apply optional hip translation
    if (params.contains("hip_translation") && params.value("hip_translation").isObject())
    {
        if (DzBone* hip = findBone(skel, "hip"))
        {
            const QJsonObject tr = params.value("hip_translation").toObject();
            if (tr.contains("x")) hip->getXPosControl()->setValue(static_cast<float>(tr.value("x").toDouble()));
            if (tr.contains("y")) hip->getYPosControl()->setValue(static_cast<float>(tr.value("y").toDouble()));
            if (tr.contains("z")) hip->getZPosControl()->setValue(static_cast<float>(tr.value("z").toDouble()));
        }
    }

    // Update skeleton world transforms after torso/spine/hip rotations before solving limb IK
    skel->update();

    // 3. Solve all limb IK targets in the same undo transaction (no nested undo holds)
    QJsonArray ikResults;
    const QJsonArray ikArr = params.value("limb_ik_targets").toArray();
    for (const QJsonValue& iv : ikArr)
    {
        QJsonObject item = iv.toObject();
        ikResults.append(solveLimbIkInternal(skel, item));
    }

    if (dzUndoStack)
    {
        dzUndoStack->accept("Sketch2Pose: Full Figure Pose");
    }
    if (dzScene)
    {
        dzScene->update();
    }

    const QJsonObject collision = evaluateBodyCollisions(skel);
    QJsonObject out{
        {"ok", true},
        {"figure", skel->getName()},
        {"appliedBones", applied},
        {"missingBones", missing},
        {"ikResults", ikResults},
        {"poseValid", collision.value("poseValid").toBool(true)},
        {"violations", collision.value("violations").toArray()}
    };
    return out;
}

QJsonObject DazSceneBridge::handleSetCameraView(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    if (!cam)
    {
        return QJsonObject{{"ok", false}, {"error", "No active 3D viewport camera found."}};
    }

    DzVec3 target(0, 95, 0);
    float dist = 260.0f;
    const QString preset = params.value("preset").toString("three_quarter");
    const QString framing = params.value("framing").toString().trimmed().toLower();
    const QString subjectFacing = params.value("subject_facing_on_screen").toString().trimmed().toLower();

    if (skel)
    {
        const DzBox3 box = skel->getWSBoundingBox();
        const DzVec3 center = box.getCenter();
        target = center;
        if (framing == "bust"
            || framing == "upper_body"
            || preset == "upper_body_three_quarter"
            || preset == "upper_body_three_quarter_left"
            || preset == "upper_body_three_quarter_right"
            || preset == "upper_body_front")
        {
            DzBone* chest = findBone(skel, "spine4");
            if (!chest)
            {
                chest = findBone(skel, "spine3");
            }
            DzBone* headBone = findBone(skel, "head");
            DzBone* neck = findBone(skel, "neck1");
            if (framing == "bust" && chest && headBone)
            {
                target = (chest->getWSPos() + headBone->getWSPos()) * 0.5f + DzVec3(0.0f, 1.5f, 0.0f);
                dist = 112.0f;
            }
            else if (chest && neck)
            {
                target = (chest->getWSPos() + neck->getWSPos()) * 0.5f + DzVec3(0.0f, 3.0f, 0.0f);
                dist = 140.0f;
            }
            else
            {
                target = DzVec3(center.m_x, box.getMax().m_y - 26.0f, center.m_z);
                dist = (framing == "bust") ? 112.0f : 140.0f;
            }
        }
        else if (framing == "face_closeup" || preset == "face_closeup")
        {
            if (DzBone* head = findBone(skel, "head"))
            {
                target = head->getWSPos() + DzVec3(0.0f, 5.0f, 0.0f);
            }
            else
            {
                target = DzVec3(center.m_x, box.getMax().m_y - 12.0f, center.m_z);
            }
            dist = 55.0f;
        }
    }

    const QString focusBone = params.value("focus_bone").toString().trimmed();
    if (!focusBone.isEmpty() && skel)
    {
        if (DzBone* b = findBone(skel, focusBone))
        {
            target = b->getWSPos();
            if (!params.contains("distance_cm") && preset == "three_quarter")
            {
                dist = 95.0f;
            }
        }
    }

    if (params.contains("focus_point") && params.value("focus_point").isArray())
    {
        const QJsonArray fp = params.value("focus_point").toArray();
        if (fp.size() == 3)
        {
            target = DzVec3(fp[0].toDouble(), fp[1].toDouble(), fp[2].toDouble());
        }
    }

    if (params.contains("distance_cm") && params.value("distance_cm").toDouble() > 5.0)
    {
        dist = static_cast<float>(params.value("distance_cm").toDouble());
    }

    if (params.contains("zoom_factor") && params.value("zoom_factor").toDouble() > 0.05)
    {
        dist = std::max(15.0f, dist / static_cast<float>(params.value("zoom_factor").toDouble()));
    }

    if (params.contains("focal_length_mm") && params.value("focal_length_mm").toDouble() >= 10.0)
    {
        cam->setFocalLength(params.value("focal_length_mm").toDouble());
    }

    if (preset == "frame_figure" && skel)
    {
        const float aspect = (vp3d && vp3d->height() > 0)
            ? (static_cast<float>(vp3d->width()) / vp3d->height())
            : 1.25f;
        cam->frame(skel->getWSBoundingBox(), aspect);
        dzScene->update();
        return handleGetCameraState();
    }

    DzVec3 pos(target.m_x, target.m_y, target.m_z + dist);
    if (params.contains("yaw_deg"))
    {
        const double yawRad = qDegreesToRadians(params.value("yaw_deg").toDouble(0.0));
        const double pitchRad = qDegreesToRadians(std::max(-80.0, std::min(80.0, params.value("pitch_deg").toDouble(2.0))));
        const double cosP = std::cos(pitchRad);
        pos = DzVec3(
            target.m_x + static_cast<float>(dist * cosP * std::sin(yawRad)),
            target.m_y + static_cast<float>(dist * std::sin(pitchRad)),
            target.m_z + static_cast<float>(dist * cosP * std::cos(yawRad))
        );
    }
    else if (!subjectFacing.isEmpty())
    {
        // Derive camera yaw from figure's live chest forward vector so chestFacingOnScreen is deterministic
        double baseYawDeg = 0.0;
        if (skel)
        {
            DzBone* chest = findBone(skel, "spine4");
            if (!chest)
            {
                chest = findBone(skel, "hip");
            }
            if (chest)
            {
                DzVec3 cf = chest->getWSRot().getZAxis();
                baseYawDeg = qRadiansToDegrees(std::atan2(cf.m_x, cf.m_z));
            }
        }
        double offsetYawDeg = 0.0;
        if (subjectFacing == "viewer_left" || subjectFacing == "three_quarter_viewer_left")
        {
            offsetYawDeg = 35.0;
        }
        else if (subjectFacing == "viewer_right" || subjectFacing == "three_quarter_viewer_right")
        {
            offsetYawDeg = -35.0;
        }
        else if (subjectFacing == "back" || subjectFacing == "away")
        {
            offsetYawDeg = 180.0;
        }
        const double yawRad = qDegreesToRadians(baseYawDeg + offsetYawDeg);
        const double pitchRad = qDegreesToRadians(std::max(-80.0, std::min(80.0, params.value("pitch_deg").toDouble(2.0))));
        const double cosP = std::cos(pitchRad);
        pos = DzVec3(
            target.m_x + static_cast<float>(dist * cosP * std::sin(yawRad)),
            target.m_y + static_cast<float>(dist * std::sin(pitchRad)),
            target.m_z + static_cast<float>(dist * cosP * std::cos(yawRad))
        );
    }
    else if (params.contains("pitch_deg"))
    {
        const double pitchRad = qDegreesToRadians(std::max(-80.0, std::min(80.0, params.value("pitch_deg").toDouble(2.0))));
        const double cosP = std::cos(pitchRad);
        pos = DzVec3(
            target.m_x,
            target.m_y + static_cast<float>(dist * std::sin(pitchRad)),
            target.m_z + static_cast<float>(dist * cosP)
        );
    }
    else if (preset == "back")
    {
        pos = DzVec3(target.m_x, target.m_y, target.m_z - dist);
    }
    else if (preset == "left")
    {
        pos = DzVec3(target.m_x + dist, target.m_y, target.m_z);
    }
    else if (preset == "right")
    {
        pos = DzVec3(target.m_x - dist, target.m_y, target.m_z);
    }
    else if (preset == "top")
    {
        pos = DzVec3(target.m_x, target.m_y + dist, target.m_z + 10.0f);
    }
    else if (preset == "three_quarter_left" || preset == "upper_body_three_quarter_left")
    {
        pos = DzVec3(target.m_x + dist * 0.57f, target.m_y + 8.0f, target.m_z + dist * 0.82f);
    }
    else if (preset == "three_quarter"
             || preset == "three_quarter_right"
             || preset == "upper_body_three_quarter"
             || preset == "upper_body_three_quarter_right")
    {
        pos = DzVec3(target.m_x - dist * 0.55f, target.m_y + 8.0f, target.m_z + dist * 0.83f);
    }

    cam->setWSPos(pos);
    cam->aimAt(target);
    cam->setFocalDistance((pos - target).length());
    dzScene->update();
    QJsonObject camResp = handleGetCameraState();
    if (skel)
    {
        const ViewportCameraProj proj = ViewportCameraProj::fromViewport(vp3d, cam);
        camResp["poseSummary"] = computePoseSummary(skel, proj);
    }
    return camResp;
}

QJsonObject DazSceneBridge::handleGetCameraState()
{
    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    if (!cam)
    {
        return QJsonObject{{"ok", false}, {"error", "No active 3D viewport camera found."}};
    }

    const DzVec3 camPos = cam->getWSPos();
    const DzVec3 focalPt = cam->getFocalPoint();
    const DzVec3 diff = camPos - focalPt;
    const double horizDist = std::sqrt(diff.m_x * diff.m_x + diff.m_z * diff.m_z);
    const double yawDeg = qRadiansToDegrees(std::atan2(diff.m_x, diff.m_z));
    const double pitchDeg = qRadiansToDegrees(std::atan2(diff.m_y, std::max(1e-3, horizDist)));

    return QJsonObject{
        {"ok", true},
        {"cameraName", cam->getName()},
        {"cameraLabel", cam->getLabel()},
        {"pos", vecToJson(camPos, 2)},
        {"focalPoint", vecToJson(focalPt, 2)},
        {"yawDeg", std::round(yawDeg * 10.0) / 10.0},
        {"pitchDeg", std::round(pitchDeg * 10.0) / 10.0},
        {"focalLengthMm", std::round(cam->getFocalLength() * 100.0) / 100.0},
        {"focalDistanceCm", std::round(cam->getFocalDistance() * 100.0) / 100.0},
        {"fovDeg", std::round(qRadiansToDegrees(cam->getFieldOfView()) * 100.0) / 100.0}
    };
}

QJsonObject DazSceneBridge::handleNavigateCamera(const QJsonObject& params)
{
    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    if (!cam)
    {
        return QJsonObject{{"ok", false}, {"error", "No active 3D viewport camera found."}};
    }

    DzVec3 pos = cam->getWSPos();
    DzVec3 target = cam->getFocalPoint();

    const bool focusCenter = params.value("focus_center").toBool(false);
    const QString focusBone = params.value("focus_bone").toString().trimmed();
    if (focusCenter || !focusBone.isEmpty())
    {
        if (DzSkeleton* skel = findFigure(params.value("figure_name").toString()))
        {
            DzVec3 newTarget = target;
            bool hasNewTarget = false;
            if (focusCenter)
            {
                const DzBox3 box = skel->getWSBoundingBox();
                newTarget = box.getCenter();
                hasNewTarget = true;
            }
            else if (DzBone* b = findBone(skel, focusBone))
            {
                newTarget = b->getWSPos();
                hasNewTarget = true;
            }
            if (hasNewTarget)
            {
                const DzVec3 shift = newTarget - target;
                pos += shift;
                target = newTarget;
            }
        }
    }

    // Pan along camera right / up axes
    const double panRight = params.value("pan_right_cm").toDouble(0.0);
    const double panUp = params.value("pan_up_cm").toDouble(0.0);
    if (std::abs(panRight) > 1e-4 || std::abs(panUp) > 1e-4)
    {
        DzVec3 fwd = target - pos;
        if (fwd.length() < 1e-4f)
        {
            fwd = DzVec3(0, 0, -1);
        }
        fwd.normalize();
        DzVec3 right = fwd.cross(DzVec3(0, 1, 0));
        if (right.length() < 1e-4f)
        {
            right = DzVec3(1, 0, 0);
        }
        right.normalize();
        DzVec3 up = right.cross(fwd);
        up.normalize();

        const DzVec3 delta = right * static_cast<float>(panRight) + up * static_cast<float>(panUp);
        pos += delta;
        target += delta;
    }

    DzVec3 offset = pos - target;
    double dist = std::max(15.0, static_cast<double>(offset.length()));

    if (params.contains("dolly_cm"))
    {
        dist = std::max(15.0, dist - params.value("dolly_cm").toDouble(0.0));
    }
    if (params.contains("zoom_factor") && params.value("zoom_factor").toDouble() > 0.05)
    {
        dist = std::max(15.0, dist / params.value("zoom_factor").toDouble());
    }

    double yaw = std::atan2(offset.m_x, offset.m_z);
    double horiz = std::sqrt(static_cast<double>(offset.m_x) * offset.m_x + static_cast<double>(offset.m_z) * offset.m_z);
    double pitch = std::atan2(offset.m_y, std::max(1e-4, horiz));

    yaw += qDegreesToRadians(params.value("orbit_yaw_deg").toDouble(0.0));
    pitch = std::max(
        qDegreesToRadians(-80.0),
        std::min(qDegreesToRadians(80.0), pitch + qDegreesToRadians(params.value("orbit_pitch_deg").toDouble(0.0)))
    );

    const double cosP = std::cos(pitch);
    pos = DzVec3(
        target.m_x + static_cast<float>(dist * cosP * std::sin(yaw)),
        target.m_y + static_cast<float>(dist * std::sin(pitch)),
        target.m_z + static_cast<float>(dist * cosP * std::cos(yaw))
    );

    if (params.contains("focal_length_mm") && params.value("focal_length_mm").toDouble() >= 10.0)
    {
        cam->setFocalLength(params.value("focal_length_mm").toDouble());
    }

    cam->setWSPos(pos);
    cam->aimAt(target);
    cam->setFocalDistance(static_cast<double>(dist));
    dzScene->update();
    return handleGetCameraState();
}

QJsonObject DazSceneBridge::handleRenderViewportPreview(const QJsonObject& params)
{
    const QString outPath = params.value("output_path").toString();
    if (outPath.isEmpty())
    {
        return QJsonObject{{"ok", false}, {"error", "output_path is required"}};
    }
    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    if (!vp3d)
    {
        return QJsonObject{{"ok", false}, {"error", "No active 3D viewport found."}};
    }

    const QImage img = vp3d->captureImage();
    if (img.isNull())
    {
        return QJsonObject{{"ok", false}, {"error", "captureImage() returned null"}};
    }
    QDir().mkpath(QFileInfo(outPath).absolutePath());
    const bool saved = img.save(outPath);
    return QJsonObject{{"ok", saved}, {"output_path", outPath}};
}

QJsonObject DazSceneBridge::handleRunDazScript(const QJsonObject& params)
{
    const QString code = params.value("script").toString();
    const QString scriptPath = params.value("script_path").toString();
    if (code.trimmed().isEmpty() && scriptPath.trimmed().isEmpty())
    {
        return QJsonObject{{"ok", false}, {"error", "Provide either 'script' or 'script_path'."}};
    }

    DzTSharedPointer<DzScript> script(new DzScript());
    if (!code.trimmed().isEmpty())
    {
        script->setCode(code);
    }
    else if (!script->loadFromFile(scriptPath))
    {
        return QJsonObject{{"ok", false}, {"error", "Failed to load DAZ script file: " + scriptPath}};
    }

    if (dzUndoStack)
    {
        dzUndoStack->beginHold();
    }

    const bool ok = script->execute();
    if (dzScene)
    {
        dzScene->update();
    }

    if (dzUndoStack)
    {
        if (ok)
        {
            dzUndoStack->accept(QStringLiteral("AI Run DAZ Script"));
        }
        else
        {
            dzUndoStack->cancel();
        }
    }

    QJsonObject resp{{"ok", ok}};
    if (!ok)
    {
        resp["error"] = script->errorMessage();
        resp["error_line"] = script->errorLine();
    }
    return resp;
}

QJsonObject DazSceneBridge::handleFitCameraAndCoreToKeypoints(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    if (!skel)
    {
        return QJsonObject{{"ok", false}, {"error", "No figure found in scene."}};
    }

    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    if (!cam)
    {
        return QJsonObject{{"ok", false}, {"error", "No active 3D viewport camera found."}};
    }

    const QJsonObject rawKp = params.value("keypoints").toObject();
    QJsonObject kpObj;
    for (auto it = rawKp.constBegin(); it != rawKp.constEnd(); ++it)
    {
        kpObj[LandmarkAtlas::canonicalKeypointName(it.key())] = it.value();
    }
    QJsonObject visObj;
    {
        const QJsonObject rawVis = params.value("visibility").toObject();
        for (auto it = rawVis.constBegin(); it != rawVis.constEnd(); ++it)
        {
            visObj[LandmarkAtlas::canonicalKeypointName(it.key())] = it.value();
        }
    }
    if (kpObj.isEmpty())
    {
        return QJsonObject{{"ok", false}, {"error", "keypoints object is required."}};
    }

    auto hasKp = [&](const QString& name, double& uOut, double& vOut) -> bool {
        const QJsonArray arr = kpObj.value(name).toArray();
        if (arr.size() >= 2)
        {
            uOut = arr[0].toDouble();
            vOut = arr[1].toDouble();
            return true;
        }
        return false;
    };

    const bool useHold = !params.value("_no_undo").toBool(false);
    if (dzUndoStack && useHold)
    {
        dzUndoStack->beginHold();
    }

    if (params.value("reset_first").toBool(true))
    {
        resetSkeletonPose(skel);
    }

    DzBone* hip = findBone(skel, "hip");
    DzBone* spine1 = findBone(skel, "spine1");
    DzBone* spine2 = findBone(skel, "spine2");
    DzBone* spine3 = findBone(skel, "spine3");
    DzBone* spine4 = findBone(skel, "spine4");
    DzBone* chest = spine4 ? spine4 : (spine3 ? spine3 : hip);
    DzBone* neck1 = findBone(skel, "neck1");
    DzBone* neck2 = findBone(skel, "neck2");
    DzBone* head = findBone(skel, "head");
    DzBone* lClav = findBone(skel, "l_shoulder");
    DzBone* rClav = findBone(skel, "r_shoulder");

    LandmarkAtlas::ensureCalibrated(skel);
    auto lmWorld = [&](const QString& kpName, DzVec3& out) -> bool {
        return LandmarkAtlas::world(skel, kpName, cam->getWSPos(), out);
    };

    // Stage 1: Establish and LOCK the camera view FIRST (never changed again during pose fitting).
    if (!params.value("keep_camera").toBool(false))
    {
        double focalMm = params.value("focal_length_mm").toDouble(50.0);
        if (focalMm >= 10.0)
        {
            cam->setFocalLength(focalMm);
        }

        double lsu = 0.0, lsv = 0.0, rsu = 0.0, rsv = 0.0;
        double hu = 0.0, hv = 0.0, nu = 0.0, nv = 0.0;
        double elu = 0.0, elv = 0.0, eru = 0.0, erv = 0.0;
        double cu = 0.0, cv = 0.0;
        const bool hasShoulders = hasKp("l_shoulder", lsu, lsv) && hasKp("r_shoulder", rsu, rsv);
        const bool hasNose = hasKp("nose", nu, nv);
        const bool hasHeadCtr = hasKp("head", hu, hv);
        const bool hasEarL = hasKp("ear_l", elu, elv);
        const bool hasEarR = hasKp("ear_r", eru, erv);
        const bool hasFaceGaze = hasNose && (hasEarL || hasEarR || hasHeadCtr);
        const double faceGazeDx = hasNose
            ? (hasEarL ? (nu - elu) : (hasEarR ? (nu - eru) : (nu - hu)))
            : 0.0;
        const bool hasChest = hasKp("chest", cu, cv);
        const QJsonObject poseIntentObj = params.value("pose_intent").toObject();
        const QString hf = poseIntentObj.value("head_facing_on_screen").toString();

        double baseYawDeg = 0.0;
        if (chest)
        {
            const DzVec3 cf = chest->getWSRot().getZAxis();
            baseYawDeg = qRadiansToDegrees(std::atan2(cf.m_x, cf.m_z));
        }

        const bool frontShoulders = hasShoulders && (lsu - rsu) > 0.04;
        const bool backShoulders = hasShoulders && (lsu - rsu) < -0.05;
        const bool torsoClearlyLeft = frontShoulders && hasChest && (std::abs(cu - rsu) < std::abs(lsu - cu) * 0.60);
        const bool torsoClearlyRight = frontShoulders && hasChest && (std::abs(lsu - cu) < std::abs(cu - rsu) * 0.60);
        const bool faceClearlyLeft = (hasFaceGaze && faceGazeDx < -0.025)
            || hf == QStringLiteral("profile_viewer_left")
            || hf == QStringLiteral("three_quarter_viewer_left");
        const bool faceClearlyRight = (hasFaceGaze && faceGazeDx > 0.025)
            || hf == QStringLiteral("profile_viewer_right")
            || hf == QStringLiteral("three_quarter_viewer_right");

        double yawDeg = params.value("yaw_deg").toDouble(0.0);
        if (!params.contains("yaw_deg"))
        {
            double offsetYawDeg = 0.0;
            if (backShoulders)
            {
                offsetYawDeg = 180.0;
            }
            else if (hasFaceGaze)
            {
                const double mag = std::abs(faceGazeDx);
                const double refThresh = (hasEarL || hasEarR) ? 0.09 : 0.05;
                const double yawMag = mag > refThresh ? 75.0 : (mag > 0.04 ? 45.0 : 20.0);
                if (faceGazeDx < -0.02)
                {
                    offsetYawDeg = yawMag;
                }
                else if (faceGazeDx > 0.02)
                {
                    offsetYawDeg = -yawMag;
                }
            }
            else if (torsoClearlyLeft)
            {
                offsetYawDeg = 50.0;
            }
            else if (torsoClearlyRight)
            {
                offsetYawDeg = -50.0;
            }
            yawDeg = baseYawDeg + offsetYawDeg;
        }
        else
        {
            // Guard against a caller/LLM passing the opposite yaw sign (e.g. -25 instead of +55 for viewer-left).
            if ((torsoClearlyLeft && !faceClearlyRight && yawDeg < 10.0) || (!torsoClearlyRight && faceClearlyLeft && yawDeg < 10.0))
            {
                const double mag = std::clamp(std::abs(yawDeg) > 25.0 ? std::abs(yawDeg) : 50.0, 40.0, 75.0);
                yawDeg = baseYawDeg + mag;
            }
            else if ((torsoClearlyRight && !faceClearlyLeft && yawDeg > -10.0) || (!torsoClearlyLeft && faceClearlyRight && yawDeg > -10.0))
            {
                const double mag = std::clamp(std::abs(yawDeg) > 25.0 ? std::abs(yawDeg) : 50.0, 40.0, 75.0);
                yawDeg = baseYawDeg - mag;
            }
        }

        const double pitchDeg = std::clamp(params.value("pitch_deg").toDouble(2.0), -60.0, 60.0);
        DzVec3 target = (chest && head)
            ? ((chest->getWSPos() + head->getWSPos()) * 0.5f)
            : (chest ? chest->getWSPos() : DzVec3(0.0f, 120.0f, 0.0f));
        float dist = 130.0f;

        const double yawRad = qDegreesToRadians(yawDeg);
        const double pitchRad = qDegreesToRadians(pitchDeg);
        const double cosP = std::cos(pitchRad);
        const DzVec3 dirOffset(
            static_cast<float>(cosP * std::sin(yawRad)),
            static_cast<float>(std::sin(pitchRad)),
            static_cast<float>(cosP * std::cos(yawRad))
        );

        auto applyCam = [&](const DzVec3& tgt, float d) {
            const DzVec3 pos = tgt + dirOffset * d;
            cam->setFocalDistance(d);
            cam->setWSPos(pos);
            cam->aimAt(tgt);
            dzScene->update();
        };

        applyCam(target, dist);

        // Apply the estimated head/torso 3D pitch/tilt BEFORE the camera dolly/pan fit, so framing accounts for it.
        if (params.value("pose_intent").isObject())
        {
            applyPoseIntentInternal(skel, params.value("pose_intent").toObject());
            skel->update();
            dzScene->update();
        }

        // Analytic multi-anchor median dolly + pan iterations so 3D span and centroid match sketch [u, v]
        const QPair<const char*, const char*> scalePairs[] = {
            {"head_top", "chest"}, {"head_top", "chin"}, {"head_top", "hip"},
            {"nose", "chest"}, {"chin", "chest"}, {"ear_l", "nose"}, {"ear_r", "nose"},
            {"head", "chest"}, {"head", "chin"}, {"head", "hip"},
            {"l_shoulder", "r_shoulder"}, {"chest", "hip"},
            {"hip", "l_knee"}, {"hip", "r_knee"},
            {"l_knee", "l_ankle"}, {"r_knee", "r_ankle"}
        };
        for (int it = 0; it < 3; ++it)
        {
            ViewportCameraProj proj = ViewportCameraProj::fromViewport(vp3d, cam);
            if (!proj.valid)
            {
                break;
            }

            std::vector<double> ratios;
            for (const auto& pair : scalePairs)
            {
                double tuA = 0.0, tvA = 0.0, tuB = 0.0, tvB = 0.0;
                DzVec3 pA, pB;
                if (!hasKp(pair.first, tuA, tvA) || !hasKp(pair.second, tuB, tvB))
                {
                    continue;
                }
                if (!lmWorld(pair.first, pA) || !lmWorld(pair.second, pB))
                {
                    continue;
                }
                double auA = 0.0, avA = 0.0, adA = 0.0;
                double auB = 0.0, avB = 0.0, adB = 0.0;
                if (proj.projectPoint(pA, auA, avA, adA) && proj.projectPoint(pB, auB, avB, adB))
                {
                    const double span3d = std::hypot(auB - auA, avB - avA);
                    const double span2d = std::hypot(tuB - tuA, tvB - tvA);
                    if (span3d > 0.04 && span2d > 0.04)
                    {
                        ratios.push_back(span3d / span2d);
                    }
                }
            }
            if (!ratios.empty())
            {
                std::sort(ratios.begin(), ratios.end());
                const double medRatio = ratios[ratios.size() / 2];
                dist = static_cast<float>(std::clamp(static_cast<double>(dist) * medRatio, 35.0, 450.0));
                applyCam(target, dist);
                proj = ViewportCameraProj::fromViewport(vp3d, cam);
            }

            const char* anchorNames[] = {
                "head_top", "ear_l", "ear_r", "nose", "chin", "neck_base",
                "chest", "l_shoulder", "r_shoulder", "hip", "l_hip", "r_hip"
            };
            double sumDu = 0.0;
            double sumDv = 0.0;
            int cnt = 0;
            for (const char* anchorName : anchorNames)
            {
                double tu = 0.0, tv = 0.0;
                DzVec3 anchorWs;
                if (hasKp(anchorName, tu, tv) && lmWorld(anchorName, anchorWs))
                {
                    double au = 0.0, av = 0.0, ad = 0.0;
                    if (proj.projectPoint(anchorWs, au, av, ad))
                    {
                        sumDu += (au - tu);
                        sumDv += (av - tv);
                        ++cnt;
                    }
                }
            }
            if (cnt > 0 && proj.tanHalfAfY > 1e-4 && proj.tanHalfAfX > 1e-4)
            {
                const double avgDu = sumDu / cnt;
                const double avgDv = sumDv / cnt;
                const double worldW = 2.0 * static_cast<double>(dist) * proj.tanHalfAfX
                    * (proj.rw / std::max(1, proj.af.width()));
                const double worldH = 2.0 * static_cast<double>(dist) * proj.tanHalfAfY
                    * (proj.rh / std::max(1, proj.af.height()));
                const float panRight = static_cast<float>(avgDu * worldW);
                const float panUp = static_cast<float>(-avgDv * worldH);
                target += proj.camRight * panRight + proj.camUp * panUp;
                applyCam(target, dist);
            }
        }
    }

    // Camera is now LOCKED for all remaining stages.
    ViewportCameraProj lockedProj = ViewportCameraProj::fromViewport(vp3d, cam);
    if (params.value("keep_camera").toBool(false) && params.value("reset_first").toBool(true) && params.value("pose_intent").isObject())
    {
        applyPoseIntentInternal(skel, params.value("pose_intent").toObject());
        skel->update();
        dzScene->update();
    }
    if (!lockedProj.valid)
    {
        if (dzUndoStack && useHold)
        {
            dzUndoStack->cancel();
        }
        return QJsonObject{{"ok", false}, {"error", "Failed to capture locked viewport camera projection."}};
    }

    auto runCoordDescent = [&](const QList<DzFloatProperty*>& dofs, auto& evalFn, const float* scales, int numScales, int sweeps) {
        double bestCost = evalFn();
        for (int s = 0; s < numScales; ++s)
        {
            const float step = scales[s];
            for (int sweep = 0; sweep < sweeps; ++sweep)
            {
                bool improved = false;
                for (DzFloatProperty* prop : dofs)
                {
                    if (!prop)
                    {
                        continue;
                    }
                    const float curVal = prop->getValue();
                    const float minV = prop->getMin();
                    const float maxV = prop->getMax();
                    const bool hasBounds = (minV < maxV);
                    for (int dir = 0; dir < 2; ++dir)
                    {
                        const float delta = (dir == 0) ? step : -step;
                        float cand = curVal + delta;
                        if (hasBounds)
                        {
                            cand = std::clamp(cand, minV, maxV);
                        }
                        if (std::abs(cand - curVal) < 1e-4f)
                        {
                            continue;
                        }
                        prop->setValue(cand);
                        skel->update();
                        const double c = evalFn();
                        if (c < bestCost - 1e-6)
                        {
                            bestCost = c;
                            improved = true;
                            break;
                        }
                        prop->setValue(curVal);
                        skel->update();
                    }
                }
                if (!improved)
                {
                    break;
                }
            }
        }
    };

    // Per-keypoint fit terms (weights scaled by the AI-reported visibility of each dot).
    struct TermDef
    {
        const char* kp;
        double w;
    };
    struct FitTerm
    {
        QString kp;
        double u;
        double v;
        double w;
    };
    auto visW = [&](const QString& name) -> double {
        const QString s = visObj.value(name).toString("visible");
        return s == "guess" ? 0.45 : (s == "occluded" ? 0.65 : 1.0);
    };
    auto buildTerms = [&](const TermDef* defs, int count) {
        std::vector<FitTerm> out;
        for (int i = 0; i < count; ++i)
        {
            double u = 0.0;
            double v = 0.0;
            if (hasKp(defs[i].kp, u, v))
            {
                out.push_back({QString::fromLatin1(defs[i].kp), u, v, defs[i].w * visW(defs[i].kp)});
            }
        }
        return out;
    };

    // Stage 2: Lower back -> Torso -> Shoulders (center outward)
    {
        QList<DzFloatProperty*> torsoDofs;
        auto addRotDofs = [&](DzBone* b) {
            if (!b)
            {
                return;
            }
            torsoDofs.append(b->getXRotControl());
            torsoDofs.append(b->getYRotControl());
            torsoDofs.append(b->getZRotControl());
        };
        // Always allow hip rotation (regularized by the 30 deg penalty below) so bust/waist-up
        // sketches without hip keypoints can still lean and turn the torso naturally.
        addRotDofs(hip);
        addRotDofs(spine1);
        addRotDofs(spine2);
        addRotDofs(spine3);
        addRotDofs(spine4);
        if (lClav)
        {
            torsoDofs.append(lClav->getYRotControl());
            torsoDofs.append(lClav->getZRotControl());
        }
        if (rClav)
        {
            torsoDofs.append(rClav->getYRotControl());
            torsoDofs.append(rClav->getZRotControl());
        }

        const TermDef torsoDefs[] = {
            {"chest", 1.0}, {"l_shoulder", 0.9}, {"r_shoulder", 0.9}, {"hip", 1.0}, {"head_top", 0.45},
            {"head", 0.25}, {"neck_base", 0.85}, {"l_hip", 0.8}, {"r_hip", 0.8}
        };
        const std::vector<FitTerm> torsoTerms = buildTerms(torsoDefs, 9);

        // Pose-intent priors: the 2D keypoints cannot observe depth-wise lean, so regularize toward the estimate.
        QHash<DzFloatProperty*, double> torsoPrior;
        for (DzFloatProperty* p : torsoDofs)
        {
            if (p)
            {
                torsoPrior.insert(p, p->getValue());
            }
        }

        auto addDirErr = [&](const QString& lmA, const QString& lmB, double weight) {
            double tuA = 0.0, tvA = 0.0, tuB = 0.0, tvB = 0.0;
            if (!hasKp(lmA, tuA, tvA) || !hasKp(lmB, tuB, tvB))
            {
                return 0.0;
            }
            DzVec3 wsA, wsB;
            if (!lmWorld(lmA, wsA) || !lmWorld(lmB, wsB))
            {
                return 0.0;
            }
            double auA = 0.0, avA = 0.0, adA = 0.0;
            double auB = 0.0, avB = 0.0, adB = 0.0;
            if (!lockedProj.projectPoint(wsA, auA, avA, adA) || !lockedProj.projectPoint(wsB, auB, avB, adB))
            {
                return 0.0;
            }
            const double tDx = tuB - tuA;
            const double tDy = tvB - tvA;
            const double aDx = auB - auA;
            const double aDy = avB - avA;
            const double tLen = std::hypot(tDx, tDy);
            const double aLen = std::hypot(aDx, aDy);
            if (tLen < 0.025 || aLen < 0.025)
            {
                return 0.0;
            }
            const double cosT = std::clamp((tDx * aDx + tDy * aDy) / (tLen * aLen), -1.0, 1.0);
            return weight * visW(lmA) * visW(lmB) * 120.0 * (1.0 - cosT);
        };

        auto evalTorso = [&]() -> double {
            double cost = 0.0;
            auto addBoneErr = [&](const QString& lmName, double tu, double tv, double w) {
                DzVec3 ws;
                if (!lmWorld(lmName, ws))
                {
                    return;
                }
                double au = 0.0, av = 0.0, ad = 0.0;
                if (lockedProj.projectPoint(ws, au, av, ad))
                {
                    const double du = (au - tu) * 120.0;
                    const double dv = (av - tv) * 120.0;
                    cost += w * (huber(du) + huber(dv));
                }
            };
            for (const FitTerm& t : torsoTerms)
            {
                addBoneErr(t.kp, t.u, t.v, t.w);
            }
            cost += addDirErr(QStringLiteral("r_shoulder"), QStringLiteral("l_shoulder"), 1.2);
            cost += addDirErr(QStringLiteral("r_hip"), QStringLiteral("l_hip"), 1.0);
            cost += addDirErr(QStringLiteral("hip"), QStringLiteral("chest"), 1.2);
            double dummyU = 0.0, dummyV = 0.0;
            const bool hasAnyHipKp = hasKp("hip", dummyU, dummyV) || hasKp("l_hip", dummyU, dummyV) || hasKp("r_hip", dummyU, dummyV);
            if (hip)
            {
                DzFloatProperty* hipCtl[3] = {hip->getXRotControl(), hip->getYRotControl(), hip->getZRotControl()};
                for (int hi = 0; hi < 3; ++hi)
                {
                    DzFloatProperty* c = hipCtl[hi];
                    if (!c)
                    {
                        continue;
                    }
                    const double a = std::abs(static_cast<double>(c->getValue()));
                    if (!hasAnyHipKp && (hi == 0 || hi == 2))
                    {
                        cost += 0.25 * a * a;
                        if (a > 10.0)
                        {
                            cost += 12.0 * (a - 10.0) * (a - 10.0);
                        }
                    }
                    else if (a > 30.0)
                    {
                        cost += 5.0 * (a - 30.0) * (a - 30.0);
                    }
                }
            }
            for (DzFloatProperty* p : torsoDofs)
            {
                if (p)
                {
                    const double v = p->getValue() - torsoPrior.value(p, 0.0);
                    cost += 0.03 * v * v;
                }
            }
            return cost;
        };

        const float torsoScales[4] = {10.0f, 4.0f, 1.5f, 0.5f};
        runCoordDescent(torsoDofs, evalTorso, torsoScales, 4, 3);
        clampBoneRotationsToLimits(hip, true);
        clampBoneRotationsToLimits(spine1, true);
        clampBoneRotationsToLimits(spine2, true);
        clampBoneRotationsToLimits(spine3, true);
        clampBoneRotationsToLimits(spine4, true);
        clampBoneRotationsToLimits(lClav, true);
        clampBoneRotationsToLimits(rClav, true);
        skel->update();
    }

    // Stage 3: Neck & Head (camera & torso locked)
    {
        QList<DzFloatProperty*> headDofs;
        auto addRotDofs = [&](DzBone* b) {
            if (!b)
            {
                return;
            }
            headDofs.append(b->getXRotControl());
            headDofs.append(b->getYRotControl());
            headDofs.append(b->getZRotControl());
        };
        addRotDofs(neck1);
        addRotDofs(neck2);
        addRotDofs(head);

        int specificFaceCount = 0;
        for (const char* fk : {"nose", "chin", "eye_l", "eye_r", "ear_l", "ear_r", "ear", "brow", "cheekbone", "cheekbone_l", "cheekbone_r"})
        {
            double u = 0.0, v = 0.0;
            if (hasKp(fk, u, v))
            {
                ++specificFaceCount;
            }
        }
        const double genericHeadW = (specificFaceCount >= 2) ? 0.25 : 1.0;

        const TermDef headDefs[] = {
            {"head_top", 1.1}, {"nose", 1.2}, {"chin", 1.1}, {"ear", 1.15}, {"ear_l", 1.15}, {"ear_r", 1.15},
            {"eye_l", 0.85}, {"eye_r", 0.85}, {"head", genericHeadW}, {"brow", 0.45}, {"cheekbone", 0.35}
        };
        const std::vector<FitTerm> headTerms = buildTerms(headDefs, 11);

        QHash<DzFloatProperty*, double> headPrior;
        for (DzFloatProperty* p : headDofs)
        {
            if (p)
            {
                headPrior.insert(p, p->getValue());
            }
        }

        auto addHeadDirErr = [&](const QString& lmA, const QString& lmB, double weight) {
            double tuA = 0.0, tvA = 0.0, tuB = 0.0, tvB = 0.0;
            if (!hasKp(lmA, tuA, tvA) || !hasKp(lmB, tuB, tvB))
            {
                return 0.0;
            }
            DzVec3 wsA, wsB;
            if (!lmWorld(lmA, wsA) || !lmWorld(lmB, wsB))
            {
                return 0.0;
            }
            double auA = 0.0, avA = 0.0, adA = 0.0;
            double auB = 0.0, avB = 0.0, adB = 0.0;
            if (!lockedProj.projectPoint(wsA, auA, avA, adA) || !lockedProj.projectPoint(wsB, auB, avB, adB))
            {
                return 0.0;
            }
            const double tDx = tuB - tuA;
            const double tDy = tvB - tvA;
            const double aDx = auB - auA;
            const double aDy = avB - avA;
            const double tLen = std::hypot(tDx, tDy);
            const double aLen = std::hypot(aDx, aDy);
            if (tLen < 0.02 || aLen < 0.02)
            {
                return 0.0;
            }
            const double cosT = std::clamp((tDx * aDx + tDy * aDy) / (tLen * aLen), -1.0, 1.0);
            return weight * visW(lmA) * visW(lmB) * 120.0 * (1.0 - cosT);
        };

        auto evalHead = [&]() -> double {
            double cost = 0.0;
            auto addPtErr = [&](const QString& lmName, double tu, double tv, double w) {
                DzVec3 pt;
                if (!lmWorld(lmName, pt))
                {
                    return;
                }
                double au = 0.0, av = 0.0, ad = 0.0;
                if (lockedProj.projectPoint(pt, au, av, ad))
                {
                    const double du = (au - tu) * 120.0;
                    const double dv = (av - tv) * 120.0;
                    cost += w * (huber(du) + huber(dv));
                }
            };
            for (const FitTerm& t : headTerms)
            {
                addPtErr(t.kp, t.u, t.v, t.w);
            }
            cost += addHeadDirErr(QStringLiteral("ear_l"), QStringLiteral("nose"), 0.80);
            cost += addHeadDirErr(QStringLiteral("ear_r"), QStringLiteral("nose"), 0.80);
            cost += addHeadDirErr(QStringLiteral("ear"), QStringLiteral("nose"), 0.70);
            cost += addHeadDirErr(QStringLiteral("chin"), QStringLiteral("head_top"), 0.75);
            cost += addHeadDirErr(QStringLiteral("nose"), QStringLiteral("chin"), 0.65);
            cost += addHeadDirErr(QStringLiteral("ear_l"), QStringLiteral("eye_l"), 0.60);
            cost += addHeadDirErr(QStringLiteral("ear_r"), QStringLiteral("eye_r"), 0.60);
            cost += addHeadDirErr(QStringLiteral("eye_r"), QStringLiteral("eye_l"), 0.65);
            for (DzFloatProperty* p : headDofs)
            {
                if (p)
                {
                    const double v = p->getValue() - headPrior.value(p, 0.0);
                    double rw = 0.08;
                    if (neck1 && p == neck1->getXRotControl())
                    {
                        rw = 0.55;
                    }
                    else if (neck2 && p == neck2->getXRotControl())
                    {
                        rw = 0.35;
                    }
                    cost += rw * v * v;
                }
            }
            for (DzBone* hb : {neck1, neck2, head})
            {
                if (hb && hb->getZRotControl())
                {
                    const double zv = static_cast<double>(hb->getZRotControl()->getValue());
                    cost += 0.08 * zv * zv;
                }
            }
            return cost;
        };

        const float headScales[4] = {12.0f, 4.0f, 1.5f, 0.5f};
        runCoordDescent(headDofs, evalHead, headScales, 4, 3);
        clampBoneRotationsToLimits(neck1, true);
        clampBoneRotationsToLimits(neck2, true);
        clampBoneRotationsToLimits(head, true);
        skel->update();
    }

    if (dzUndoStack && useHold)
    {
        dzUndoStack->accept("Sketch2Pose: Fit Camera and Core");
    }
    dzScene->update();

    // Shoulders/clavicles count as fitted only when both shoulder keypoints were present.
    {
        double su = 0.0;
        double sv = 0.0;
        if (hasKp("l_shoulder", su, sv) && hasKp("r_shoulder", su, sv))
        {
            g_coreFittedSkel = skel;
        }
    }

    QJsonObject coreProj;
    auto recordLm = [&](const QString& key, const QString& lmName) {
        DzVec3 ws;
        if (!lmWorld(lmName, ws))
        {
            return;
        }
        double au = 0.0, av = 0.0, ad = 0.0;
        if (lockedProj.projectPoint(ws, au, av, ad))
        {
            coreProj[key] = QJsonArray{std::round(au * 1000.0) / 1000.0, std::round(av * 1000.0) / 1000.0};
        }
    };
    recordLm("head", "head");
    recordLm("nose", "nose");
    recordLm("chin", "chin");
    recordLm("chest", "chest");
    recordLm("l_shoulder", "l_shoulder");
    recordLm("r_shoulder", "r_shoulder");
    recordLm("hip", "hip");

    return QJsonObject{
        {"ok", true},
        {"cameraLocked", true},
        {"camera", handleGetCameraState()},
        {"coreScreenPos", coreProj},
        {"poseSummary", computePoseSummary(skel, lockedProj)},
        {"message", "Camera locked and core (lower back -> torso -> shoulders -> neck -> head) fitted to keypoints. Do NOT call set_camera_view or navigate_camera; proceed to limb IK."}
    };
}

QJsonObject DazSceneBridge::handleCalibrateLandmarks(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    if (!skel)
    {
        return QJsonObject{{"ok", false}, {"error", "No figure found in scene."}};
    }
    QJsonObject report;
    const bool ok = LandmarkAtlas::calibrate(skel, &report);
    return QJsonObject{
        {"ok", ok},
        {"figure", skel->getName()},
        {"report", report}
    };
}

QJsonObject DazSceneBridge::handleGetLandmarkPositions(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    if (!skel)
    {
        return QJsonObject{{"ok", false}, {"error", "No figure found in scene."}};
    }
    if (!LandmarkAtlas::ensureCalibrated(skel))
    {
        return QJsonObject{{"ok", false}, {"error", "Landmark atlas calibration failed (no head bone?)."}};
    }

    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    const ViewportCameraProj proj = ViewportCameraProj::fromViewport(vp3d, cam);
    const DzVec3 camPos = cam ? cam->getWSPos() : DzVec3(0.0f, 0.0f, 0.0f);

    QStringList requested;
    const QJsonArray namesArr = params.value("names").toArray();
    for (const QJsonValue& v : namesArr)
    {
        requested.append(v.toString());
    }
    if (requested.isEmpty())
    {
        requested = LandmarkAtlas::names();
    }

    QJsonObject out;
    QJsonArray missing;
    for (const QString& reqName : requested)
    {
        DzVec3 ws;
        if (!LandmarkAtlas::world(skel, reqName, camPos, ws))
        {
            missing.append(reqName);
            continue;
        }
        QJsonValue screen = QJsonValue::Null;
        double u = 0.0;
        double v = 0.0;
        double depth = 0.0;
        if (proj.projectPoint(ws, u, v, depth))
        {
            screen = QJsonArray{std::round(u * 10000.0) / 10000.0, std::round(v * 10000.0) / 10000.0};
        }
        out[reqName] = QJsonObject{
            {"atlas", LandmarkAtlas::resolveAlias(reqName)},
            {"wsPos", vecToJson(ws, 2)},
            {"screenPos", screen},
            {"depthCm", std::round(depth * 10.0) / 10.0}
        };
    }

    const QJsonObject rep = LandmarkAtlas::lastReport(skel);
    return QJsonObject{
        {"ok", true},
        {"uvRect", QJsonObject{
            {"x", proj.rx / std::max(1, proj.vw)},
            {"y", proj.ry / std::max(1, proj.vh)},
            {"w", proj.rw / std::max(1, proj.vw)},
            {"h", proj.rh / std::max(1, proj.vh)}
        }},
        {"landmarks", out},
        {"missing", missing},
        {"atlasMeshTrusted", rep.value("meshTrusted").toBool(false)},
        {"atlasFrameCheck", rep.value("frameCheck").toObject()}
    };
}

QJsonObject DazSceneBridge::handleSelfTestRoundtrip(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    if (!skel || !cam)
    {
        return QJsonObject{{"ok", false}, {"error", "Self-test needs a figure and an active 3D viewport camera."}};
    }

    const int cases = std::clamp(params.value("cases").toInt(3), 1, 8);
    quint32 seed = static_cast<quint32>(params.value("seed").toInt(12345));
    auto rnd = [&]() -> double {
        seed = seed * 1664525u + 1013904223u;
        return (static_cast<double>((seed >> 8) & 0xFFFFu) / 65535.0) * 2.0 - 1.0;
    };

    if (dzUndoStack)
    {
        dzUndoStack->beginHold();
    }

    resetSkeletonPose(skel);
    QJsonObject atlasReport;
    LandmarkAtlas::calibrate(skel, &atlasReport);

    // Fixed whole-figure test camera (front view, 50 mm).
    const DzBox3 box = skel->getWSBoundingBox();
    const DzVec3 center = box.getCenter();
    const double boxH = std::max(50.0, static_cast<double>(box.getMax().m_y - box.getMin().m_y));
    cam->setFocalLength(50.0);
    auto placeCam = [&](double dist) {
        cam->setFocalDistance(static_cast<float>(dist));
        cam->setWSPos(DzVec3(center.m_x, center.m_y, center.m_z + static_cast<float>(dist)));
        cam->aimAt(center);
        dzScene->update();
    };
    placeCam(300.0);
    ViewportCameraProj probe = ViewportCameraProj::fromViewport(vp3d, cam);
    const double dist = std::clamp(boxH * 0.56 / std::max(1e-3, probe.tanHalfAfY), 120.0, 700.0);
    placeCam(dist);
    const ViewportCameraProj proj = ViewportCameraProj::fromViewport(vp3d, cam);
    const DzVec3 camPos = cam->getWSPos();

    struct KpMap
    {
        const char* kp;
        const char* atlas;
    };
    const KpMap kps[] = {
        {"head", "head_center"}, {"nose", "nose"}, {"chin", "chin"}, {"chest", "chest"},
        {"l_shoulder", "l_shoulder"}, {"r_shoulder", "r_shoulder"},
        {"l_elbow", "l_elbow"}, {"r_elbow", "r_elbow"},
        {"l_wrist", "l_wrist"}, {"r_wrist", "r_wrist"},
        {"l_mid_tip", "l_mid_tip"}, {"r_mid_tip", "r_mid_tip"}
    };

    struct PoseBone
    {
        const char* name;
        double rx;
        double ry;
        double rz;
    };
    const PoseBone poseBones[] = {
        {"hip", 4, 8, 4}, {"spine1", 6, 8, 5}, {"spine2", 6, 8, 5}, {"spine3", 5, 6, 4}, {"spine4", 5, 6, 4},
        {"neck1", 8, 10, 6}, {"neck2", 6, 8, 5}, {"head", 8, 12, 6},
        {"l_shoulder", 0, 6, 10}, {"r_shoulder", 0, 6, 10},
        {"l_upperarm", 30, 25, 40}, {"r_upperarm", 30, 25, 40},
        {"l_hand", 10, 10, 10}, {"r_hand", 10, 10, 10}
    };

    QJsonArray caseResults;
    double sumPx = 0.0;
    double sumCm = 0.0;
    double maxPx = 0.0;
    double maxCm = 0.0;
    int nPoints = 0;
    QJsonObject worstByKeypoint;

    for (int c = 0; c < cases; ++c)
    {
        resetSkeletonPose(skel);

        for (const PoseBone& pb : poseBones)
        {
            DzBone* b = findBone(skel, pb.name);
            if (!b)
            {
                continue;
            }
            b->getXRotControl()->setValue(static_cast<float>(rnd() * pb.rx));
            b->getYRotControl()->setValue(static_cast<float>(rnd() * pb.ry));
            b->getZRotControl()->setValue(static_cast<float>(rnd() * pb.rz));
            clampBoneRotationsToLimits(b, true);
        }
        for (const char* fn : {"l_forearm", "r_forearm"})
        {
            DzBone* b = findBone(skel, fn);
            if (!b)
            {
                continue;
            }
            DzFloatProperty* hinge = b->getYRotControl();
            for (DzFloatProperty* cand : {b->getXRotControl(), b->getYRotControl(), b->getZRotControl()})
            {
                if ((cand->getMax() - cand->getMin()) > (hinge->getMax() - hinge->getMin()))
                {
                    hinge = cand;
                }
            }
            const float limit = (std::abs(hinge->getMax()) >= std::abs(hinge->getMin())) ? hinge->getMax() : hinge->getMin();
            hinge->setValue(static_cast<float>(limit * (0.2 + 0.5 * (rnd() * 0.5 + 0.5))));
        }
        skel->update();
        dzScene->update();

        QJsonObject gtUv;
        QHash<QString, DzVec3> gtWs;
        for (const KpMap& k : kps)
        {
            DzVec3 ws;
            double u = 0.0;
            double v = 0.0;
            double d = 0.0;
            if (LandmarkAtlas::world(skel, k.atlas, camPos, ws) && proj.projectPoint(ws, u, v, d))
            {
                gtUv[k.kp] = QJsonArray{u, v};
                gtWs.insert(k.kp, ws);
            }
        }

        // Solve from neutral using only the 2D keypoints (no depth hints), exactly like the production flow.
        resetSkeletonPose(skel);
        QJsonObject fitParams{
            {"keypoints", gtUv},
            {"reset_first", false},
            {"keep_camera", true},
            {"_no_undo", true}
        };
        const QJsonObject fitRes = handleFitCameraAndCoreToKeypoints(fitParams);

        QJsonArray ikResults;
        for (const QString side : {QStringLiteral("left"), QStringLiteral("right")})
        {
            const QString p = side == "left" ? QStringLiteral("l") : QStringLiteral("r");
            QJsonObject ik{
                {"limb", side + "_arm"}
            };
            if (gtUv.contains(p + "_wrist"))
            {
                ik["screen_uv"] = gtUv.value(p + "_wrist");
            }
            if (gtUv.contains(p + "_elbow"))
            {
                ik["elbow_screen_uv"] = gtUv.value(p + "_elbow");
            }
            if (gtUv.contains(p + "_mid_tip"))
            {
                ik["fingertip_screen_uv"] = gtUv.value(p + "_mid_tip");
            }
            if (ik.contains("screen_uv"))
            {
                const QJsonObject r = solveLimbIkInternal(skel, ik);
                ikResults.append(QJsonObject{{"limb", side + "_arm"}, {"ok", r.value("ok").toBool(false)}});
            }
        }
        skel->update();
        dzScene->update();

        QJsonArray perKp;
        double caseSumPx = 0.0;
        double caseMaxPx = 0.0;
        double caseSumCm = 0.0;
        int caseN = 0;
        for (const KpMap& k : kps)
        {
            if (!gtWs.contains(k.kp))
            {
                continue;
            }
            DzVec3 ws;
            double u = 0.0;
            double v = 0.0;
            double d = 0.0;
            if (!LandmarkAtlas::world(skel, k.atlas, camPos, ws) || !proj.projectPoint(ws, u, v, d))
            {
                continue;
            }
            const QJsonArray g = gtUv.value(k.kp).toArray();
            const double px = std::hypot((u - g[0].toDouble()) * proj.rw, (v - g[1].toDouble()) * proj.rh);
            const double cm = (ws - gtWs.value(k.kp)).length();
            const double depthErr = (ws - gtWs.value(k.kp)).dot(proj.camFwd);
            perKp.append(QJsonObject{
                {"keypoint", k.kp},
                {"pxError", std::round(px * 10.0) / 10.0},
                {"error3dCm", std::round(cm * 10.0) / 10.0},
                {"depthErrorCm", std::round(depthErr * 10.0) / 10.0}
            });
            caseSumPx += px;
            caseMaxPx = std::max(caseMaxPx, px);
            caseSumCm += cm;
            ++caseN;
            sumPx += px;
            sumCm += cm;
            maxPx = std::max(maxPx, px);
            maxCm = std::max(maxCm, cm);
            ++nPoints;
            const double prev = worstByKeypoint.value(k.kp).toDouble(0.0);
            if (px > prev)
            {
                worstByKeypoint[k.kp] = std::round(px * 10.0) / 10.0;
            }
        }

        QJsonObject angleErr;
        {
            struct SegDir
            {
                const char* name;
                const char* from;
                const char* to;
            };
            const SegDir segs[] = {
                {"l_upperarm_dir", "l_shoulder", "l_elbow"}, {"l_forearm_dir", "l_elbow", "l_wrist"},
                {"r_upperarm_dir", "r_shoulder", "r_elbow"}, {"r_forearm_dir", "r_elbow", "r_wrist"},
                {"spine_dir", "chest", "head"}
            };
            for (const SegDir& sg : segs)
            {
                const char* atlasFrom = (QString(sg.from) == "head") ? "head_center" : sg.from;
                const char* atlasTo = (QString(sg.to) == "head") ? "head_center" : sg.to;
                DzVec3 a;
                DzVec3 bpt;
                if (!gtWs.contains(sg.from) || !gtWs.contains(sg.to)
                    || !LandmarkAtlas::world(skel, atlasFrom, camPos, a) || !LandmarkAtlas::world(skel, atlasTo, camPos, bpt))
                {
                    continue;
                }
                DzVec3 gd = gtWs.value(sg.to) - gtWs.value(sg.from);
                DzVec3 sd = bpt - a;
                if (gd.length() < 1e-3f || sd.length() < 1e-3f)
                {
                    continue;
                }
                gd.normalize();
                sd.normalize();
                const double cosA = std::clamp(static_cast<double>(gd.dot(sd)), -1.0, 1.0);
                angleErr[sg.name] = std::round(std::acos(cosA) * 180.0 / M_PI * 10.0) / 10.0;
            }
        }

        caseResults.append(QJsonObject{
            {"case", c},
            {"fitOk", fitRes.value("ok").toBool(false)},
            {"ik", ikResults},
            {"meanPx", caseN ? std::round(caseSumPx / caseN * 10.0) / 10.0 : 0.0},
            {"maxPx", std::round(caseMaxPx * 10.0) / 10.0},
            {"meanCm", caseN ? std::round(caseSumCm / caseN * 10.0) / 10.0 : 0.0},
            {"boneAngleErrorDeg", angleErr},
            {"keypoints", perKp}
        });
    }

    if (dzUndoStack)
    {
        dzUndoStack->cancel();
    }
    dzScene->update();

    return QJsonObject{
        {"ok", true},
        {"figure", skel->getName()},
        {"cases", cases},
        {"viewport", QJsonObject{{"w", proj.vw}, {"h", proj.vh}, {"uvRectW", proj.rw}, {"uvRectH", proj.rh}}},
        {"summary", QJsonObject{
            {"meanPx", nPoints ? std::round(sumPx / nPoints * 10.0) / 10.0 : 0.0},
            {"maxPx", std::round(maxPx * 10.0) / 10.0},
            {"meanCm3d", nPoints ? std::round(sumCm / nPoints * 10.0) / 10.0 : 0.0},
            {"maxCm3d", std::round(maxCm * 10.0) / 10.0},
            {"worstPxByKeypoint", worstByKeypoint}
        }},
        {"atlas", atlasReport},
        {"caseResults", caseResults},
        {"note", "Synthetic ground truth: landmarks of a randomly posed figure are projected to 2D and fed back to the production solver from a neutral pose with no depth hints. Large 3D/depth error with small px error means depth ambiguity; large px error means a solver or mapping defect. Scene state is rolled back after the test."}
    };
}

QJsonObject DazSceneBridge::handleSetSketchFrame(const QJsonObject& params)
{
    double aspect = params.value("aspect").toDouble(0.0);
    if (aspect <= 0.0)
    {
        const double w = params.value("width").toDouble(0.0);
        const double h = params.value("height").toDouble(0.0);
        if (w > 0.0 && h > 0.0)
        {
            aspect = w / h;
        }
    }
    if (aspect <= 0.0 && params.contains("sketch_path"))
    {
        const QImage img(params.value("sketch_path").toString());
        if (!img.isNull() && img.height() > 0)
        {
            aspect = static_cast<double>(img.width()) / static_cast<double>(img.height());
        }
    }
    g_sketchAspect = (aspect > 0.05) ? aspect : 0.0;

    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    const ViewportCameraProj proj = ViewportCameraProj::fromViewport(vp3d, cam);
    return QJsonObject{
        {"ok", true},
        {"sketchAspect", g_sketchAspect},
        {"uvRect", QJsonObject{
            {"x", proj.rx / std::max(1, proj.vw)},
            {"y", proj.ry / std::max(1, proj.vh)},
            {"w", proj.rw / std::max(1, proj.vw)},
            {"h", proj.rh / std::max(1, proj.vh)}
        }},
        {"note", "All [u, v] keypoints are now fractions of this centered rectangle (the reference image frame), preserving image proportions."}
    };
}

QJsonObject DazSceneBridge::handleCalibrateRotations(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    if (!skel)
    {
        return QJsonObject{{"ok", false}, {"error", "No figure found in scene."}};
    }
    if (!LandmarkAtlas::ensureCalibrated(skel))
    {
        return QJsonObject{{"ok", false}, {"error", "Landmark atlas calibration failed."}};
    }

    const double stepDeg = std::clamp(params.value("step_deg").toDouble(10.0), 2.0, 30.0);
    QSet<QString> onlyBones;
    for (const QJsonValue& v : params.value("bones").toArray())
    {
        onlyBones.insert(v.toString());
    }

    const DzBoneList allBones = skel->getAllBones();

    // Save every rotation, then work from the neutral (all-zero) pose.
    struct Saved
    {
        DzBone* bone;
        double r[3];
    };
    std::vector<Saved> saved;
    for (DzBone* b : allBones)
    {
        if (!b)
        {
            continue;
        }
        saved.push_back({b, {b->getXRotControl()->getValue(), b->getYRotControl()->getValue(), b->getZRotControl()->getValue()}});
        b->getXRotControl()->setValue(0.0f);
        b->getYRotControl()->setValue(0.0f);
        b->getZRotControl()->setValue(0.0f);
    }
    skel->update();

    const DzVec3 frameO = skel->getWSPos();
    const DzQuat skelRot = skel->getWSRot();
    DzVec3 fx = skelRot.getXAxis();
    DzVec3 fy = skelRot.getYAxis();
    DzVec3 fz = skelRot.getZAxis();
    fx.normalize();
    fy.normalize();
    fz.normalize();
    auto toFrameVec = [&](const DzVec3& v) -> DzVec3 {
        return DzVec3(v.dot(fx), v.dot(fy), v.dot(fz));
    };
    auto toFramePos = [&](const DzVec3& p) -> DzVec3 {
        return toFrameVec(p - frameO);
    };

    const QStringList lmNames = LandmarkAtlas::names();
    const DzVec3 farCam(0.0f, 100.0f, 5000.0f);
    auto snapLandmarks = [&]() {
        QHash<QString, DzVec3> out;
        for (const QString& n : lmNames)
        {
            DzVec3 ws;
            if (LandmarkAtlas::world(skel, n, farCam, ws))
            {
                out.insert(n, toFramePos(ws));
            }
        }
        return out;
    };
    auto snapBones = [&]() {
        QHash<DzBone*, DzVec3> out;
        for (DzBone* b : allBones)
        {
            if (b)
            {
                out.insert(b, toFramePos(b->getWSPos()));
            }
        }
        return out;
    };
    auto isDescendant = [&](DzBone* candidate, DzBone* ancestor) -> bool {
        DzNode* n = candidate ? candidate->getNodeParent() : nullptr;
        while (n)
        {
            if (n == ancestor)
            {
                return true;
            }
            n = n->getNodeParent();
        }
        return false;
    };
    auto vecJson = [](const DzVec3& v, double scale = 1.0) -> QJsonArray {
        return QJsonArray{
            std::round(v.m_x * scale * 100.0) / 100.0,
            std::round(v.m_y * scale * 100.0) / 100.0,
            std::round(v.m_z * scale * 100.0) / 100.0
        };
    };
    auto motionWords = [](const DzVec3& d) -> QString {
        const double mag = std::sqrt(static_cast<double>(d.m_x) * d.m_x + static_cast<double>(d.m_y) * d.m_y
                                     + static_cast<double>(d.m_z) * d.m_z);
        if (mag < 1e-3)
        {
            return QStringLiteral("no visible motion");
        }
        struct Comp
        {
            double v;
            const char* pos;
            const char* neg;
        };
        std::vector<Comp> comps = {
            {static_cast<double>(d.m_z), "forward", "backward"},
            {static_cast<double>(d.m_y), "up", "down"},
            {static_cast<double>(d.m_x), "to figure-left", "to figure-right"}
        };
        std::sort(comps.begin(), comps.end(), [](const Comp& a, const Comp& b) { return std::abs(a.v) > std::abs(b.v); });
        QStringList parts;
        for (const Comp& c : comps)
        {
            if (std::abs(c.v) >= 0.35 * mag)
            {
                parts.append(QString::fromLatin1(c.v >= 0 ? c.pos : c.neg));
            }
        }
        return parts.join(QStringLiteral(" and "));
    };

    const QHash<QString, DzVec3> restLm = snapLandmarks();
    const QHash<DzBone*, DzVec3> restBones = snapBones();

    QJsonArray dofs;
    int measured = 0;
    int lockedCount = 0;
    for (DzBone* bone : allBones)
    {
        if (!bone || (!onlyBones.isEmpty() && !onlyBones.contains(bone->getName())))
        {
            continue;
        }
        DzFloatProperty* ctrls[3] = {bone->getXRotControl(), bone->getYRotControl(), bone->getZRotControl()};
        const char* axisNames[3] = {"x", "y", "z"};
        const DzVec3 bonePosRest = restBones.value(bone);

        // Farthest descendant at rest defines the bone's main direction.
        DzBone* farBone = nullptr;
        double farDist = 0.0;
        for (DzBone* other : allBones)
        {
            if (other && isDescendant(other, bone))
            {
                const double dist = (restBones.value(other) - bonePosRest).length();
                if (dist > farDist)
                {
                    farDist = dist;
                    farBone = other;
                }
            }
        }
        DzVec3 mainDir(0.0f, 0.0f, 0.0f);
        if (farBone && farDist > 1e-3)
        {
            mainDir = (restBones.value(farBone) - bonePosRest);
            mainDir.normalize();
        }

        for (int a = 0; a < 3; ++a)
        {
            DzFloatProperty* c = ctrls[a];
            const double rest = c->getValue();
            const double mn = c->getMin();
            const double mx = c->getMax();
            QJsonObject entry{
                {"bone", bone->getName()},
                {"axis", axisNames[a]},
                {"rotationOrder", bone->getRotationOrder().toString()},
                {"limits", QJsonArray{std::round(mn * 10.0) / 10.0, std::round(mx * 10.0) / 10.0}}
            };
            const double posRoom = mx - rest;
            const double negRoom = rest - mn;
            double step = 0.0;
            if (posRoom >= 2.0)
            {
                step = std::min(stepDeg, posRoom);
            }
            else if (negRoom >= 2.0)
            {
                step = -std::min(stepDeg, negRoom);
            }
            if (step == 0.0)
            {
                entry["locked"] = true;
                dofs.append(entry);
                ++lockedCount;
                continue;
            }

            c->setValue(static_cast<float>(rest + step));
            skel->update();
            const double sign = step > 0 ? 1.0 : -1.0;
            const double perDeg = 1.0 / std::abs(step);

            // Rotation vector omega (radians) from ALL descendants: minimize sum |omega x r - d|^2.
            //   A = sum(|r|^2 I - r r^T),  b = sum(r x d),  omega = A^-1 b
            double A[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
            double rhs[3] = {0, 0, 0};
            DzBone* tipBone = farBone;
            DzVec3 tipDisp(0.0f, 0.0f, 0.0f);
            double tipMove = 0.0;
            for (DzBone* other : allBones)
            {
                if (!other || !isDescendant(other, bone))
                {
                    continue;
                }
                const DzVec3 r = restBones.value(other) - bonePosRest;
                const DzVec3 d = toFramePos(other->getWSPos()) - restBones.value(other);
                const double rr = static_cast<double>(r.dot(r));
                const double rv[3] = {r.m_x, r.m_y, r.m_z};
                for (int i = 0; i < 3; ++i)
                {
                    for (int j = 0; j < 3; ++j)
                    {
                        A[i][j] += (i == j ? rr : 0.0) - rv[i] * rv[j];
                    }
                }
                const DzVec3 rxd = r.cross(d);
                rhs[0] += rxd.m_x;
                rhs[1] += rxd.m_y;
                rhs[2] += rxd.m_z;
                if (other == farBone)
                {
                    tipDisp = d;
                    tipMove = d.length();
                }
            }
            const double det = A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1])
                - A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0])
                + A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
            DzVec3 omega(0.0f, 0.0f, 0.0f);
            bool haveOmega = false;
            if (std::abs(det) > 1e-6)
            {
                const double inv[3][3] = {
                    {(A[1][1] * A[2][2] - A[1][2] * A[2][1]) / det, (A[0][2] * A[2][1] - A[0][1] * A[2][2]) / det, (A[0][1] * A[1][2] - A[0][2] * A[1][1]) / det},
                    {(A[1][2] * A[2][0] - A[1][0] * A[2][2]) / det, (A[0][0] * A[2][2] - A[0][2] * A[2][0]) / det, (A[0][2] * A[1][0] - A[0][0] * A[1][2]) / det},
                    {(A[1][0] * A[2][1] - A[1][1] * A[2][0]) / det, (A[0][1] * A[2][0] - A[0][0] * A[2][1]) / det, (A[0][0] * A[1][1] - A[0][1] * A[1][0]) / det}
                };
                omega = DzVec3(
                    static_cast<float>(inv[0][0] * rhs[0] + inv[0][1] * rhs[1] + inv[0][2] * rhs[2]),
                    static_cast<float>(inv[1][0] * rhs[0] + inv[1][1] * rhs[1] + inv[1][2] * rhs[2]),
                    static_cast<float>(inv[2][0] * rhs[0] + inv[2][1] * rhs[1] + inv[2][2] * rhs[2]));
                haveOmega = omega.length() > 1e-5f;
            }

            QJsonObject lmEffect;
            for (auto it = restLm.constBegin(); it != restLm.constEnd(); ++it)
            {
                DzVec3 ws;
                if (!LandmarkAtlas::world(skel, it.key(), farCam, ws))
                {
                    continue;
                }
                const DzVec3 d = toFramePos(ws) - it.value();
                if (d.length() >= 0.3f)
                {
                    lmEffect[it.key()] = vecJson(d, sign);
                }
            }

            entry["step_deg"] = std::round(std::abs(step) * 10.0) / 10.0;
            entry["landmark_cm_per_step"] = lmEffect;
            if (haveOmega)
            {
                const double measuredDeg = static_cast<double>(omega.length()) * 180.0 / M_PI;
                DzVec3 axisVec = omega;
                axisVec.normalize();
                const bool twist = (mainDir.length() > 0.5f) && std::abs(axisVec.dot(mainDir)) > 0.85;
                entry["rotation_axis_figure_frame"] = vecJson(axisVec, sign);
                entry["measured_rotation_deg"] = std::round(measuredDeg * 10.0) / 10.0;
                entry["twist_about_bone_axis"] = twist;
                if (tipBone)
                {
                    entry["tip_bone"] = tipBone->getName();
                }
                entry["tip_displacement_cm_per_step"] = vecJson(tipDisp, sign);
                entry["bone_main_direction"] = vecJson(mainDir);
                entry["positive_value_moves"] = twist
                    ? QStringLiteral("twists the limb about its own axis")
                    : (tipMove > 0.05
                        ? QStringLiteral("swings the limb %1").arg(motionWords(tipDisp * static_cast<float>(sign)))
                        : QStringLiteral("rotates the limb about axis (%1, %2, %3)")
                              .arg(axisVec.m_x * sign, 0, 'f', 2).arg(axisVec.m_y * sign, 0, 'f', 2).arg(axisVec.m_z * sign, 0, 'f', 2));
            }
            else
            {
                entry["positive_value_moves"] = QStringLiteral("rotates in place (no descendant bones; see landmark effects)");
            }
            entry["deg_per_step_sign"] = sign;
            entry["perDegScale"] = perDeg;
            dofs.append(entry);
            ++measured;

            c->setValue(static_cast<float>(rest));
            skel->update();
        }
    }

    for (const Saved& s : saved)
    {
        s.bone->getXRotControl()->setValue(static_cast<float>(s.r[0]));
        s.bone->getYRotControl()->setValue(static_cast<float>(s.r[1]));
        s.bone->getZRotControl()->setValue(static_cast<float>(s.r[2]));
    }
    skel->update();
    if (dzScene)
    {
        dzScene->update();
    }

    // Optional query: only the rotations that move one keypoint, strongest first.
    const QString queryKeypoint = params.value("keypoint").toString().trimmed();
    if (queryKeypoint.isEmpty() && onlyBones.isEmpty())
    {
        // Full table requested: save it to disk (too large to return) and return a summary.
        const QString path = bridgeDataDir() + QStringLiteral("/rotation_dictionary.json");
        const bool saved = writeJsonFile(path, QJsonObject{
            {"figure", skel->getName()},
            {"figureFrame", "x = figure-left, y = up, z = forward (cm)"},
            {"convention", "Vectors describe the effect of INCREASING the control value by step_deg."},
            {"stepDeg", stepDeg},
            {"dofs", dofs}
        });
        return QJsonObject{
            {"ok", true},
            {"saved_to", saved ? path : QString()},
            {"measuredDofs", measured},
            {"lockedDofs", lockedCount},
            {"hint", "Query one keypoint (keypoint=...) or specific bones (bones=[...]) for compact results."}
        };
    }
    if (!queryKeypoint.isEmpty())
    {
        const QString lm = LandmarkAtlas::resolveAlias(queryKeypoint);
        struct Hit
        {
            QJsonObject entry;
            double mag;
        };
        std::vector<Hit> hits;
        for (const QJsonValue& dv : dofs)
        {
            const QJsonObject d = dv.toObject();
            const QJsonArray eff = d.value("landmark_cm_per_step").toObject().value(lm).toArray();
            if (eff.size() != 3)
            {
                continue;
            }
            const double step = std::max(1e-6, d.value("step_deg").toDouble(1.0));
            QJsonObject out{
                {"bone", d.value("bone")},
                {"axis", d.value("axis")},
                {"limits", d.value("limits")},
                {"keypoint_cm_per_degree", QJsonArray{eff[0].toDouble() / step, eff[1].toDouble() / step, eff[2].toDouble() / step}},
                {"positive_value_moves", d.value("positive_value_moves")}
            };
            hits.push_back({out, std::hypot(std::hypot(eff[0].toDouble(), eff[1].toDouble()), eff[2].toDouble()) / step});
        }
        std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.mag > b.mag; });
        QJsonArray ranked;
        const int top = std::clamp(params.value("top").toInt(12), 1, 60);
        for (int i = 0; i < static_cast<int>(hits.size()) && i < top; ++i)
        {
            ranked.append(hits[static_cast<size_t>(i)].entry);
        }
        return QJsonObject{
            {"ok", true},
            {"keypoint", lm},
            {"figureFrame", "x = figure-left, y = up, z = forward (cm)"},
            {"rotations_moving_this_keypoint", ranked}
        };
    }

    return QJsonObject{
        {"ok", true},
        {"figure", skel->getName()},
        {"figureFrame", "x = figure-left, y = up, z = forward (cm)"},
        {"convention", "All vectors describe the effect of INCREASING the control value (positive direction) by step_deg; landmark_cm_per_step and tip_displacement are cm per step_deg degrees."},
        {"stepDeg", stepDeg},
        {"measuredDofs", measured},
        {"lockedDofs", lockedCount},
        {"dofs", dofs}
    };
}

namespace {

// ---------------------------------------------------------------------------------------------
// Joint camera + pose solving (camera is a variable, not an assumption)
// ---------------------------------------------------------------------------------------------

struct CamTerm
{
    DzVec3 ws;
    double u;
    double v;
    double w;
};

struct CamParams
{
    double yawDeg = 0.0;
    double pitchDeg = 0.0;
    double dist = 250.0;
    DzVec3 target{0.0f, 100.0f, 0.0f};
    double focalMm = 50.0;
    double baseFocalMm = 50.0;
};

ViewportCameraProj projFromParams(const ViewportCameraProj& base, const CamParams& p)
{
    ViewportCameraProj out = base;
    const double yaw = qDegreesToRadians(p.yawDeg);
    const double pitch = qDegreesToRadians(p.pitchDeg);
    const double cp = std::cos(pitch);
    const DzVec3 off(static_cast<float>(cp * std::sin(yaw)), static_cast<float>(std::sin(pitch)), static_cast<float>(cp * std::cos(yaw)));
    out.camPos = p.target + off * static_cast<float>(p.dist);
    DzVec3 fwd = p.target - out.camPos;
    fwd.normalize();
    DzVec3 right = fwd.cross(DzVec3(0.0f, 1.0f, 0.0f));
    if (right.length() < 1e-4f)
    {
        right = DzVec3(1.0f, 0.0f, 0.0f);
    }
    right.normalize();
    DzVec3 up = right.cross(fwd);
    up.normalize();
    out.camFwd = fwd;
    out.camRight = right;
    out.camUp = up;
    const double focalScale = p.baseFocalMm / std::max(1.0, p.focalMm);
    out.tanHalfAfX = base.tanHalfAfX * focalScale;
    out.tanHalfAfY = base.tanHalfAfY * focalScale;
    out.valid = true;
    return out;
}

double cameraCost(const ViewportCameraProj& base, const CamParams& p, const std::vector<CamTerm>& terms, const CamParams& prior)
{
    const ViewportCameraProj pr = projFromParams(base, p);
    double cost = 0.0;
    for (const CamTerm& t : terms)
    {
        double u = 0.0;
        double v = 0.0;
        double d = 0.0;
        if (!pr.projectPoint(t.ws, u, v, d))
        {
            cost += t.w * 4000.0;
            continue;
        }
        cost += t.w * (huber((u - t.u) * 120.0) + huber((v - t.v) * 120.0));
    }
    const double dy = p.yawDeg - prior.yawDeg;
    const double dp = p.pitchDeg - prior.pitchDeg;
    const double df = p.focalMm - 50.0;
    return cost + 0.005 * dy * dy + 0.025 * dp * dp + 0.02 * df * df;
}

CamParams refineCameraParams(const ViewportCameraProj& base, const CamParams& start, const std::vector<CamTerm>& terms)
{
    CamParams best = start;
    double bestCost = cameraCost(base, best, terms, start);
    const double yawS[4] = {20.0, 8.0, 3.0, 1.0};
    const double pitchS[4] = {15.0, 6.0, 2.0, 1.0};
    const double distS[4] = {40.0, 15.0, 5.0, 2.0};
    const double shiftS[4] = {12.0, 5.0, 2.0, 0.8};
    const double focalS[4] = {0.30, 0.12, 0.05, 0.02};
    for (int s = 0; s < 4; ++s)
    {
        for (int sweep = 0; sweep < 6; ++sweep)
        {
            bool improved = false;
            for (int var = 0; var < 6; ++var)
            {
                for (int dir = 0; dir < 2; ++dir)
                {
                    const double sgn = dir == 0 ? 1.0 : -1.0;
                    CamParams c = best;
                    const ViewportCameraProj cur = projFromParams(base, best);
                    switch (var)
                    {
                    case 0: c.yawDeg += sgn * yawS[s]; break;
                    case 1: c.pitchDeg = std::clamp(c.pitchDeg + sgn * pitchS[s], -70.0, 70.0); break;
                    case 2: c.dist = std::clamp(c.dist + sgn * distS[s], 40.0, 700.0); break;
                    case 3: c.target = c.target + cur.camRight * static_cast<float>(sgn * shiftS[s]); break;
                    case 4: c.target = c.target + cur.camUp * static_cast<float>(sgn * shiftS[s]); break;
                    default:
                    {
                        // Dolly-zoom: change focal length and distance together so the figure keeps its size
                        // while perspective strength (near parts looking larger) changes.
                        const double factor = 1.0 + sgn * focalS[s];
                        const double nf = std::clamp(c.focalMm * factor, 35.0, 85.0);
                        c.dist = std::clamp(c.dist * (nf / c.focalMm), 40.0, 700.0);
                        c.focalMm = nf;
                        break;
                    }
                    }
                    // The camera may refine the estimate, never abandon it: a wild camera would explain away
                    // keypoint errors that are really pose or keypoint problems.
                    c.yawDeg = std::clamp(c.yawDeg, start.yawDeg - 35.0, start.yawDeg + 35.0);
                    c.pitchDeg = std::clamp(c.pitchDeg, std::max(-30.0, start.pitchDeg - 18.0), std::min(32.0, start.pitchDeg + 18.0));
                    const double cost = cameraCost(base, c, terms, start);
                    if (cost < bestCost - 1e-9)
                    {
                        best = c;
                        bestCost = cost;
                        improved = true;
                        break;
                    }
                }
            }
            if (!improved)
            {
                break;
            }
        }
    }
    return best;
}

CamParams cameraParamsFromDaz(DzCamera* cam)
{
    CamParams p;
    const DzVec3 pos = cam->getWSPos();
    p.target = cam->getFocalPoint();
    const DzVec3 off = pos - p.target;
    p.dist = std::max(40.0, static_cast<double>(off.length()));
    p.yawDeg = qRadiansToDegrees(std::atan2(static_cast<double>(off.m_x), static_cast<double>(off.m_z)));
    p.pitchDeg = qRadiansToDegrees(std::asin(std::clamp(static_cast<double>(off.m_y) / p.dist, -1.0, 1.0)));
    p.focalMm = std::max(1.0, static_cast<double>(cam->getFocalLength()));
    p.baseFocalMm = p.focalMm;
    return p;
}

void applyCameraParams(DzCamera* cam, const CamParams& p)
{
    const double yaw = qDegreesToRadians(p.yawDeg);
    const double pitch = qDegreesToRadians(p.pitchDeg);
    const double cp = std::cos(pitch);
    const DzVec3 off(static_cast<float>(cp * std::sin(yaw)), static_cast<float>(std::sin(pitch)), static_cast<float>(cp * std::cos(yaw)));
    cam->setFocalDistance(static_cast<float>(p.dist));
    cam->setFocalLength(p.focalMm);
    cam->setWSPos(p.target + off * static_cast<float>(p.dist));
    cam->aimAt(p.target);
    if (dzScene)
    {
        dzScene->update();
    }
}

QJsonObject cameraJson(DzCamera* cam)
{
    const CamParams p = cameraParamsFromDaz(cam);
    return QJsonObject{
        {"yaw_deg", std::round(p.yawDeg * 10.0) / 10.0},
        {"pitch_deg", std::round(p.pitchDeg * 10.0) / 10.0},
        {"distance_cm", std::round(p.dist * 10.0) / 10.0},
        {"focal_length_mm", std::round(static_cast<double>(cam->getFocalLength()) * 10.0) / 10.0},
        {"target", QJsonArray{std::round(p.target.m_x * 100.0) / 100.0, std::round(p.target.m_y * 100.0) / 100.0, std::round(p.target.m_z * 100.0) / 100.0}}
    };
}

QJsonObject g_lastPoseDoc;

QJsonObject currentRotationsJson(DzSkeleton* skel)
{
    QJsonObject rots;
    const DzBoneList bones = skel->getAllBones();
    for (DzBone* b : bones)
    {
        if (!b)
        {
            continue;
        }
        const double x = b->getXRotControl()->getValue();
        const double y = b->getYRotControl()->getValue();
        const double z = b->getZRotControl()->getValue();
        if (std::abs(x) > 0.01 || std::abs(y) > 0.01 || std::abs(z) > 0.01)
        {
            rots[b->getName()] = QJsonObject{
                {"x", std::round(x * 100.0) / 100.0}, {"y", std::round(y * 100.0) / 100.0}, {"z", std::round(z * 100.0) / 100.0}
            };
        }
    }
    return rots;
}

} // namespace

QJsonObject DazSceneBridge::handleSolvePose(const QJsonObject& callParams)
{
    // A saved pose document (hand-editable JSON) can supply any field; explicit call parameters win.
    QJsonObject params = callParams;
    const QString documentPath = callParams.value("document_path").toString();
    if (!documentPath.isEmpty())
    {
        const QJsonObject doc = readJsonFile(documentPath);
        if (doc.isEmpty())
        {
            return QJsonObject{{"ok", false}, {"error", QString("Pose document not found or invalid: %1").arg(documentPath)}};
        }
        for (const char* key : {"keypoints", "visibility", "framing", "pose_intent", "depth_hints", "user_rotations", "sketch_path"})
        {
            if (!params.contains(key) && doc.contains(key))
            {
                params[key] = doc.value(key);
            }
        }
        // Fresh start: only reuse valid numeric yaw/pitch when not explicitly re-estimating camera.
        const bool reestimateCam = params.value("reestimate_camera").toBool(false);
        const QJsonObject docCam = doc.value("camera_initial").toObject();
        if (!reestimateCam && !params.value("yaw_deg").isDouble() && docCam.value("yaw_deg").isDouble())
        {
            params["yaw_deg"] = docCam.value("yaw_deg");
        }
        if (!reestimateCam && !params.value("pitch_deg").isDouble() && docCam.value("pitch_deg").isDouble())
        {
            params["pitch_deg"] = docCam.value("pitch_deg");
        }
        if (!params.contains("sketch_path") && !params.contains("sketch_width") && doc.value("sketch_aspect").toDouble() > 0.05)
        {
            g_sketchAspect = doc.value("sketch_aspect").toDouble();
        }
    }
    if (params.contains("yaw_deg") && !params.value("yaw_deg").isDouble())
    {
        params.remove("yaw_deg");
    }
    if (params.contains("pitch_deg") && !params.value("pitch_deg").isDouble())
    {
        params.remove("pitch_deg");
    }
    if (params.contains("sketch_path"))
    {
        const QImage img(params.value("sketch_path").toString());
        if (!img.isNull() && img.height() > 0)
        {
            g_sketchAspect = static_cast<double>(img.width()) / img.height();
        }
    }

    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    if (!skel || !cam)
    {
        return QJsonObject{{"ok", false}, {"error", "solve_pose needs a figure and an active 3D viewport camera."}};
    }

    // Canonical keypoints and visibility.
    QJsonObject kpObj;
    const QJsonObject rawKeypoints = params.value("keypoints").toObject();
    for (auto it = rawKeypoints.constBegin(); it != rawKeypoints.constEnd(); ++it)
    {
        QJsonValue val = it.value();
        if (val.isObject())
        {
            val = val.toObject().value("uv");
        }
        if (val.isArray() && val.toArray().size() >= 2)
        {
            kpObj[LandmarkAtlas::canonicalKeypointName(it.key())] = QJsonArray{val.toArray()[0], val.toArray()[1]};
        }
    }
    if (kpObj.isEmpty())
    {
        return QJsonObject{{"ok", false}, {"error", "keypoints are required."}};
    }
    QJsonObject visObj;
    {
        const QJsonObject rawVis = params.value("visibility").toObject();
        for (auto it = rawVis.constBegin(); it != rawVis.constEnd(); ++it)
        {
            visObj[LandmarkAtlas::canonicalKeypointName(it.key())] = it.value();
        }
    }
    auto visWeight = [&](const QString& name) -> double {
        const QString s = visObj.value(name).toString("visible");
        return s == "guess" ? 0.45 : (s == "occluded" ? 0.65 : 1.0);
    };

    const double sw = params.value("sketch_width").toDouble(0.0);
    const double sh = params.value("sketch_height").toDouble(0.0);
    if (sw > 0.0 && sh > 0.0)
    {
        g_sketchAspect = sw / sh;
    }
    const int rounds = std::clamp(params.value("rounds").toInt(2), 1, 4);
    const QString framing = params.value("framing").toString().trimmed().toLower();
    const QJsonObject poseIntent = params.value("pose_intent").toObject();
    const QJsonObject depthHints = params.value("depth_hints").toObject();
    const QJsonObject userRotations = params.value("user_rotations").toObject();

    if (framing == "bust" || framing == "upper_body")
    {
        for (const char* legKey : {"r_knee", "r_ankle", "r_toe", "l_knee", "l_ankle", "l_toe"})
        {
            kpObj.remove(legKey);
        }
    }
    if (framing == "bust")
    {
        for (const char* hipKey : {"r_hip", "l_hip", "hip"})
        {
            kpObj.remove(hipKey);
        }
    }

    if (dzUndoStack)
    {
        dzUndoStack->beginHold();
    }
    resetSkeletonPose(skel);
    LandmarkAtlas::ensureCalibrated(skel);

    // Pre-flex thighs/shins when 2D hip-to-knee vertical span shows a seated/crouching pose,
    // so Round 0 framing and camera pitch start from a seated silhouette rather than standing straight.
    if (kpObj.contains("chest") && kpObj.contains("hip") && (kpObj.contains("l_knee") || kpObj.contains("r_knee")))
    {
        const double chestV = kpObj.value("chest").toArray()[1].toDouble();
        const double hipV = kpObj.value("hip").toArray()[1].toDouble();
        double kneeVSum = 0.0;
        int kneeCnt = 0;
        if (kpObj.contains("l_knee"))
        {
            kneeVSum += kpObj.value("l_knee").toArray()[1].toDouble();
            ++kneeCnt;
        }
        if (kpObj.contains("r_knee"))
        {
            kneeVSum += kpObj.value("r_knee").toArray()[1].toDouble();
            ++kneeCnt;
        }
        const double torsoSpan = hipV - chestV;
        const double thighSpan = (kneeCnt > 0) ? (kneeVSum / kneeCnt - hipV) : torsoSpan;
        if (torsoSpan > 0.06 && thighSpan < torsoSpan * 0.85)
        {
            for (const char* tn : {"l_thigh", "r_thigh"})
            {
                if (DzBone* tb = findBone(skel, tn))
                {
                    tb->getXRotControl()->setValue(-70.0f);
                    clampBoneRotationsToLimits(tb, true);
                }
            }
            for (const char* sn : {"l_shin", "r_shin"})
            {
                if (DzBone* sb = findBone(skel, sn))
                {
                    sb->getXRotControl()->setValue(75.0f);
                    clampBoneRotationsToLimits(sb, true);
                }
            }
            skel->update();
        }
    }

    // Round 0: general camera + core (torso, head) from the keypoints (or keep user's locked camera).
    QJsonObject fitParams{
        {"keypoints", kpObj},
        {"visibility", visObj},
        {"reset_first", false},
        {"keep_camera", params.value("freeze_camera").toBool(false)},
        {"focal_length_mm", params.value("focal_length_mm").toDouble(50.0)},
        {"_no_undo", true}
    };
    if (params.value("yaw_deg").isDouble())
    {
        fitParams["yaw_deg"] = params.value("yaw_deg");
    }
    if (params.value("pitch_deg").isDouble())
    {
        fitParams["pitch_deg"] = params.value("pitch_deg");
    }
    if (!poseIntent.isEmpty())
    {
        fitParams["pose_intent"] = poseIntent;
    }
    QJsonObject fitRes = handleFitCameraAndCoreToKeypoints(fitParams);

    auto uvOf = [&](const QString& name, QJsonArray& out) -> bool {
        if (!kpObj.contains(name))
        {
            return false;
        }
        out = kpObj.value(name).toArray();
        return out.size() == 2;
    };

    QJsonArray warnings;
    auto solveLimbs = [&]() -> QJsonArray {
        QJsonArray results;
        struct LimbDef
        {
            const char* limb;
            const char* prefix;
            bool arm;
        };
        const LimbDef defs[] = {
            {"left_arm", "l", true}, {"right_arm", "r", true}, {"left_leg", "l", false}, {"right_leg", "r", false}
        };
        for (const LimbDef& d : defs)
        {
            const QString p = QString::fromLatin1(d.prefix);
            QJsonArray endUv;
            QJsonArray midUv;
            QJsonArray tipUv;
            const bool hasEnd = uvOf(p + (d.arm ? "_wrist" : "_ankle"), endUv);
            if (!hasEnd)
            {
                continue;
            }
            if (!d.arm)
            {
                QJsonArray chestUv;
                const bool hasAnyHip = kpObj.contains("hip") || kpObj.contains("l_hip") || kpObj.contains("r_hip");
                if (!hasAnyHip && uvOf(QStringLiteral("chest"), chestUv) && (endUv[1].toDouble() - chestUv[1].toDouble()) < 0.55)
                {
                    warnings.append(QString("Skipped %1: leg/ankle keypoints fall in a waist-up bust frame without visible hips.").arg(QString::fromLatin1(d.limb)));
                    continue;
                }
            }
            QJsonObject ik{{"limb", QString::fromLatin1(d.limb)}, {"screen_uv", endUv}};
            if (uvOf(p + (d.arm ? "_elbow" : "_knee"), midUv))
            {
                ik[d.arm ? "elbow_screen_uv" : "knee_screen_uv"] = midUv;
            }
            if (d.arm)
            {
                if (uvOf(p + "_mid_tip", tipUv))
                {
                    ik["fingertip_screen_uv"] = tipUv;
                }
                QJsonObject digits;
                const char* digitNames[5] = {"thumb", "index", "mid", "ring", "pinky"};
                for (const char* dn : digitNames)
                {
                    QJsonArray du;
                    if (uvOf(p + "_" + QString::fromLatin1(dn) + "_tip", du))
                    {
                        digits[QString::fromLatin1(dn)] = du;
                    }
                }
                if (!digits.isEmpty())
                {
                    ik["finger_tips_screen_uv"] = digits;
                }
            }
            else if (uvOf(p + "_toe", tipUv))
            {
                ik["toe_screen_uv"] = tipUv;
            }
            const QJsonObject hints = depthHints.value(QString::fromLatin1(d.limb)).toObject();
            for (auto it = hints.constBegin(); it != hints.constEnd(); ++it)
            {
                ik[it.key()] = it.value();
            }
            const QJsonObject r = solveLimbIkInternal(skel, ik);
            results.append(r);
            const QString warn = r.value("depthSolution").toObject().value("warning").toString();
            if (!warn.isEmpty())
            {
                warnings.append(QString("%1: %2").arg(QString::fromLatin1(d.limb), warn));
            }
        }
        return results;
    };

    QJsonArray limbResults = solveLimbs();

    // Refinement rounds: camera <- all keypoints (pose fixed), then core and limbs <- camera (camera fixed).
    for (int round = 0; round < rounds; ++round)
    {
        const ViewportCameraProj base = ViewportCameraProj::fromViewport(vp3d, cam);
        // Refine camera using torso/structural anchors only (exclude knees/ankles so seated poses
        // don't tilt the camera bird's-eye, and downweight turned face details).
        static const QSet<QString> torsoCamKeys = {
            "head_top", "head", "neck_base", "chest", "l_shoulder", "r_shoulder",
            "hip", "l_hip", "r_hip"
        };
        static const QSet<QString> faceCamKeys = {
            "nose", "chin", "eye_l", "eye_r", "ear", "ear_l", "ear_r", "brow", "cheekbone"
        };
        std::vector<CamTerm> terms;
        std::vector<CamTerm> allTerms;
        int torsoAnchorCount = 0;
        for (auto it = kpObj.constBegin(); it != kpObj.constEnd(); ++it)
        {
            DzVec3 ws;
            if (LandmarkAtlas::world(skel, it.key(), cam->getWSPos(), ws))
            {
                const QJsonArray uv = it.value().toArray();
                const double w = visWeight(it.key());
                allTerms.push_back({ws, uv[0].toDouble(), uv[1].toDouble(), w});
                if (torsoCamKeys.contains(it.key()))
                {
                    terms.push_back({ws, uv[0].toDouble(), uv[1].toDouble(), w});
                    ++torsoAnchorCount;
                }
                else if (faceCamKeys.contains(it.key()))
                {
                    terms.push_back({ws, uv[0].toDouble(), uv[1].toDouble(), w * 0.15});
                }
            }
        }
        if (torsoAnchorCount < 3)
        {
            terms = allTerms;
        }
        if (!params.value("freeze_camera").toBool(false) && !terms.empty())
        {
            const CamParams start = cameraParamsFromDaz(cam);
            const CamParams refined = refineCameraParams(base, start, terms);
            applyCameraParams(cam, refined);
        }

        QJsonObject coreAgain{
            {"keypoints", kpObj},
            {"visibility", visObj},
            {"reset_first", false},
            {"keep_camera", true},
            {"_no_undo", true}
        };
        if (!poseIntent.isEmpty())
        {
            coreAgain["pose_intent"] = poseIntent;
        }
        fitRes = handleFitCameraAndCoreToKeypoints(coreAgain);
        limbResults = solveLimbs();
    }

    // Optional final camera override (pose was solved from a general view; this sets the presentation view).
    const QJsonObject finalCam = params.value("final_camera").toObject();
    if (!finalCam.isEmpty())
    {
        CamParams p = cameraParamsFromDaz(cam);
        p.yawDeg = finalCam.value("yaw_deg").toDouble(p.yawDeg);
        p.pitchDeg = finalCam.value("pitch_deg").toDouble(p.pitchDeg);
        p.dist = finalCam.value("distance_cm").toDouble(p.dist);
        p.focalMm = std::clamp(finalCam.value("focal_length_mm").toDouble(p.focalMm), 10.0, 300.0);
        applyCameraParams(cam, p);
    }

    // Final view-plane pan polish so the solved torso/head align cleanly in screen space (no low drift).
    if (!params.value("freeze_camera").toBool(false))
    {
        const ViewportCameraProj panProj = ViewportCameraProj::fromViewport(vp3d, cam);
        if (panProj.valid && panProj.tanHalfAfY > 1e-4 && panProj.tanHalfAfX > 1e-4)
        {
            const char* panAnchors[] = {
                "head_top", "chin", "nose", "ear_l", "ear_r", "head",
                "neck_base", "chest", "l_shoulder", "r_shoulder", "hip", "l_hip", "r_hip"
            };
            double wSum = 0.0;
            double sumDu = 0.0;
            double sumDv = 0.0;
            int cnt = 0;
            for (const char* an : panAnchors)
            {
                const QString k = QString::fromLatin1(an);
                QJsonArray uv;
                DzVec3 ws;
                if (uvOf(k, uv) && LandmarkAtlas::world(skel, k, cam->getWSPos(), ws))
                {
                    double au = 0.0, av = 0.0, ad = 0.0;
                    if (panProj.projectPoint(ws, au, av, ad))
                    {
                        const double w = visWeight(k);
                        sumDu += w * (au - uv[0].toDouble());
                        sumDv += w * (av - uv[1].toDouble());
                        wSum += w;
                        ++cnt;
                    }
                }
            }
            if (cnt >= 2 && wSum > 1e-4)
            {
                const double avgDu = sumDu / wSum;
                const double avgDv = sumDv / wSum;
                CamParams cp = cameraParamsFromDaz(cam);
                const double worldW = 2.0 * cp.dist * panProj.tanHalfAfX
                    * (panProj.rw / std::max(1, panProj.af.width()));
                const double worldH = 2.0 * cp.dist * panProj.tanHalfAfY
                    * (panProj.rh / std::max(1, panProj.af.height()));
                const float shiftRight = static_cast<float>(std::clamp(avgDu * worldW, -35.0, 35.0));
                const float shiftUp = static_cast<float>(std::clamp(-avgDv * worldH, -35.0, 35.0));
                cp.target += panProj.camRight * shiftRight + panProj.camUp * shiftUp;
                applyCameraParams(cam, cp);
            }
        }
    }

    // User adjustments are applied last so they always win.
    QJsonArray appliedUser;
    for (auto it = userRotations.constBegin(); it != userRotations.constEnd(); ++it)
    {
        DzBone* b = findBone(skel, it.key());
        if (!b)
        {
            warnings.append(QString("user_rotations: bone not found: %1").arg(it.key()));
            continue;
        }
        const QJsonObject r = it.value().toObject();
        if (r.contains("x")) b->getXRotControl()->setValue(static_cast<float>(r.value("x").toDouble()));
        if (r.contains("y")) b->getYRotControl()->setValue(static_cast<float>(r.value("y").toDouble()));
        if (r.contains("z")) b->getZRotControl()->setValue(static_cast<float>(r.value("z").toDouble()));
        clampBoneRotationsToLimits(b, true);
        appliedUser.append(it.key());
    }
    skel->update();
    if (dzScene)
    {
        dzScene->update();
    }

    // Residual report in the reference-image frame.
    const ViewportCameraProj finalProj = ViewportCameraProj::fromViewport(vp3d, cam);
    QJsonArray residuals;
    double sumErr = 0.0;
    double worstErr = 0.0;
    int n = 0;
    for (auto it = kpObj.constBegin(); it != kpObj.constEnd(); ++it)
    {
        DzVec3 ws;
        double u = 0.0;
        double v = 0.0;
        double d = 0.0;
        if (!LandmarkAtlas::world(skel, it.key(), cam->getWSPos(), ws) || !finalProj.projectPoint(ws, u, v, d))
        {
            continue;
        }
        const QJsonArray uv = it.value().toArray();
        const double du = u - uv[0].toDouble();
        const double dv = v - uv[1].toDouble();
        const double err = std::max(std::abs(du), std::abs(dv));
        residuals.append(QJsonObject{
            {"keypoint", it.key()},
            {"target", uv},
            {"actual", QJsonArray{std::round(u * 1000.0) / 1000.0, std::round(v * 1000.0) / 1000.0}},
            {"err", std::round(err * 1000.0) / 1000.0},
            {"pxErr", std::round(std::hypot(du * finalProj.rw, dv * finalProj.rh) * 10.0) / 10.0}
        });
        sumErr += err;
        worstErr = std::max(worstErr, err);
        ++n;
        if (err > 0.08)
        {
            warnings.append(QString("Keypoint %1 is %2% of the frame off target: re-check that dot (or its depth hint), then call solve_pose again.")
                                .arg(it.key()).arg(std::round(err * 1000.0) / 10.0));
        }
    }
    std::vector<QJsonObject> sorted;
    for (const QJsonValue& rv : residuals)
    {
        sorted.push_back(rv.toObject());
    }
    std::sort(sorted.begin(), sorted.end(), [](const QJsonObject& a, const QJsonObject& b) {
        return a.value("err").toDouble() > b.value("err").toDouble();
    });
    QJsonArray residualsSorted;
    for (const QJsonObject& o : sorted)
    {
        residualsSorted.append(o);
    }
    const double meanErr = n ? sumErr / n : 0.0;

    QJsonObject doc{
        {"version", 1},
        {"figure", skel->getName()},
        {"sketch_aspect", g_sketchAspect},
        {"sketch_path", params.value("sketch_path").toString()},
        {"framing", framing},
        {"keypoints", kpObj},
        {"visibility", visObj},
        {"pose_intent", poseIntent},
        {"depth_hints", depthHints},
        {"camera", cameraJson(cam)},
        {"camera_initial", QJsonObject{
            {"yaw_deg", params.value("yaw_deg").isDouble() ? params.value("yaw_deg") : QJsonValue()},
            {"pitch_deg", params.value("pitch_deg").isDouble() ? params.value("pitch_deg") : QJsonValue()}
        }},
        {"rotations", currentRotationsJson(skel)},
        {"user_rotations", userRotations}
    };
    g_lastPoseDoc = doc;
    const QString docName = params.value("save_as").toString(QStringLiteral("last"));
    const QString docSavePath = bridgeDataDir() + QStringLiteral("/pose_documents/") + docName + QStringLiteral(".json");
    const bool docSaved = writeJsonFile(docSavePath, doc);
    writeJsonFile(bridgeDataDir() + QStringLiteral("/pose_documents/last_session.json"), doc);

    if (dzUndoStack)
    {
        dzUndoStack->accept("Sketch2Pose: Solve Pose");
    }

    QJsonObject res{
        {"ok", true},
        {"document_saved_to", docSaved ? docSavePath : QString()},
        {"rounds", rounds},
        {"converged", meanErr < 0.03 && worstErr < 0.08},
        {"meanErr", std::round(meanErr * 1000.0) / 1000.0},
        {"worstErr", std::round(worstErr * 1000.0) / 1000.0},
        {"camera", cameraJson(cam)},
        {"residuals_worst_first", residualsSorted},
        {"warnings", warnings},
        {"poseSummary", fitRes.value("poseSummary")},
        {"limbs", limbResults},
        {"user_rotations_applied", appliedUser},
        {"pose_document", doc},
        {"note", "Camera and pose were solved jointly (camera starts general, then refines against all keypoints with a robust loss). Fix the worst residual keypoints (or user_rotations) in pose_document and call solve_pose again to continue."}
    };
    return res;
}

QJsonObject DazSceneBridge::handleLaunchPoseEditor(const QJsonObject& params)
{
    if (DazBridgeService::instance().isInternalTurnActive())
    {
        return QJsonObject{
            {"ok", true},
            {"deferred_to_host", true},
            {"editor_opened", false}
        };
    }

    QString docPath = params.value("document_path").toString();
    QJsonObject solveRes;
    const bool hasKeypoints = !params.value("keypoints").toObject().isEmpty();
    if (hasKeypoints || (docPath.isEmpty() && !params.value("sketch_path").toString().isEmpty()))
    {
        solveRes = handleSolvePose(params);
        if (!solveRes.value("ok").toBool(false))
        {
            return solveRes;
        }
        docPath = solveRes.value("document_saved_to").toString();
    }
    else if (docPath.isEmpty())
    {
        const QString lastSess = bridgeDataDir() + QStringLiteral("/pose_documents/last_session.json");
        if (QFileInfo::exists(lastSess))
        {
            docPath = lastSess;
        }
    }

    if (docPath.isEmpty() || !QFileInfo::exists(docPath))
    {
        return QJsonObject{{"ok", false}, {"error", "No pose document or keypoints available to open the 2D/3D Pose Editor."}};
    }

    DazBridgeService::instance().requestExternalPoseEditor(docPath);
    if (!solveRes.isEmpty())
    {
        solveRes["editor_opened"] = true;
        return solveRes;
    }
    return QJsonObject{
        {"ok", true},
        {"document_saved_to", docPath},
        {"editor_opened", true}
    };
}

QJsonObject DazSceneBridge::handleCapturePoseDocument(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    if (!skel || !cam)
    {
        return QJsonObject{{"ok", false}, {"error", "capture needs a figure and an active 3D viewport camera."}};
    }
    if (g_lastPoseDoc.isEmpty())
    {
        const QJsonObject persisted = readJsonFile(bridgeDataDir() + QStringLiteral("/pose_documents/last_session.json"));
        if (!persisted.isEmpty())
        {
            g_lastPoseDoc = persisted;
        }
    }
    QJsonObject doc = g_lastPoseDoc;
    doc["version"] = 1;
    doc["figure"] = skel->getName();
    doc["camera"] = cameraJson(cam);
    doc["rotations"] = currentRotationsJson(skel);
    // Rotations differing from the last solve become user adjustments, so a re-solve keeps them.
    const QJsonObject solved = g_lastPoseDoc.value("rotations").toObject();
    const QJsonObject now = doc.value("rotations").toObject();
    QJsonObject user = g_lastPoseDoc.value("user_rotations").toObject();
    for (auto it = now.constBegin(); it != now.constEnd(); ++it)
    {
        const QJsonObject a = it.value().toObject();
        const QJsonObject b = solved.value(it.key()).toObject();
        if (std::abs(a.value("x").toDouble() - b.value("x").toDouble()) > 0.5
            || std::abs(a.value("y").toDouble() - b.value("y").toDouble()) > 0.5
            || std::abs(a.value("z").toDouble() - b.value("z").toDouble()) > 0.5)
        {
            user[it.key()] = a;
        }
    }
    doc["user_rotations"] = user;
    g_lastPoseDoc = doc;
    const QString docName = params.value("save_as").toString(QStringLiteral("captured"));
    const QString docSavePath = bridgeDataDir() + QStringLiteral("/pose_documents/") + docName + QStringLiteral(".json");
    const bool docSaved = writeJsonFile(docSavePath, doc);
    writeJsonFile(bridgeDataDir() + QStringLiteral("/pose_documents/last_session.json"), doc);
    return QJsonObject{{"ok", true}, {"document_saved_to", docSaved ? docSavePath : QString()}, {"pose_document", doc}};
}

QJsonObject DazSceneBridge::handleNudgeLandmark3d(const QJsonObject& params)
{
    DzSkeleton* skel = findFigure(params.value("figure_name").toString());
    DzViewportMgr* vpMgr = dzApp ? dzApp->getInterface()->getViewportMgr() : nullptr;
    DzViewport* vp = vpMgr ? vpMgr->getActiveViewport() : nullptr;
    Dz3DViewport* vp3d = vp ? vp->get3DViewport() : nullptr;
    DzCamera* cam = vp3d ? vp3d->getCamera() : nullptr;
    if (!skel || !cam)
    {
        return QJsonObject{{"ok", false}, {"error", "nudge_landmark_3d needs a figure and active viewport camera."}};
    }
    const ViewportCameraProj proj = ViewportCameraProj::fromViewport(vp3d, cam);
    if (!proj.valid)
    {
        return QJsonObject{{"ok", false}, {"error", "Invalid 3D viewport projection."}};
    }

    const QString joint = params.value("landmark").toString().trimmed();
    const QJsonArray uvArr = params.value("screen_uv").toArray();
    if (joint.isEmpty() || uvArr.size() != 2)
    {
        return QJsonObject{{"ok", false}, {"error", "landmark and screen_uv [u,v] are required."}};
    }
    const double targetU = uvArr[0].toDouble();
    const double targetV = uvArr[1].toDouble();
    LandmarkAtlas::ensureCalibrated(skel);

    // Optional soft anchors to preserve non-dragged landmarks smoothly during interactive 3D manipulation.
    struct SoftAnchor
    {
        QString name;
        double u = 0.0;
        double v = 0.0;
        double w = 0.25;
    };
    std::vector<SoftAnchor> anchors;
    const QJsonObject anchorsObj = params.value("anchors").toObject();
    for (auto it = anchorsObj.constBegin(); it != anchorsObj.constEnd(); ++it)
    {
        const QJsonArray a = it.value().toArray();
        if (a.size() >= 2 && it.key() != joint)
        {
            anchors.push_back({it.key(), a[0].toDouble(), a[1].toDouble(), 0.20});
        }
    }

    QList<DzFloatProperty*> dofs;
    QStringList affectedBones;
    auto addBone = [&](const QString& bName, bool addX = true, bool addY = true, bool addZ = true) {
        DzBone* b = findBone(skel, bName);
        if (!b)
        {
            return;
        }
        affectedBones.append(bName);
        if (addX && b->getXRotControl())
        {
            dofs.append(b->getXRotControl());
        }
        if (addY && b->getYRotControl())
        {
            dofs.append(b->getYRotControl());
        }
        if (addZ && b->getZRotControl())
        {
            dofs.append(b->getZRotControl());
        }
    };

    const bool isTip = joint.endsWith("_tip") && (joint.startsWith("r_") || joint.startsWith("l_"));
    if (isTip)
    {
        // When tilting a hand by dragging a fingertip, don't anchor the other fingertips on the same hand
        // to their old screen positions (the whole hand should tilt freely with wrist/forearm).
        const QString sameSide = joint.left(2);
        anchors.erase(
            std::remove_if(anchors.begin(), anchors.end(), [&](const SoftAnchor& a) {
                return a.name.startsWith(sameSide) && a.name.endsWith(QStringLiteral("_tip"));
            }),
            anchors.end()
        );
    }
    if (isTip)
    {
        const bool left = joint.startsWith("l_");
        const QString pfx = left ? QStringLiteral("l_") : QStringLiteral("r_");
        addBone(pfx + "hand", true, true, true);
        addBone(pfx + "forearm", true, false, false);
        DzBone* fArm = findBone(skel, pfx + "forearm");
        if (fArm && fArm->getYRotControl() && std::abs(fArm->getYRotControl()->getValue()) < 35.0f)
        {
            addBone(pfx + "upperarm", true, false, false);
        }
        QString digit;
        if (joint.contains("thumb")) digit = QStringLiteral("thumb");
        else if (joint.contains("index")) digit = QStringLiteral("index");
        else if (joint.contains("mid")) digit = QStringLiteral("mid");
        else if (joint.contains("ring")) digit = QStringLiteral("ring");
        else if (joint.contains("pinky")) digit = QStringLiteral("pinky");
        if (!digit.isEmpty())
        {
            if (digit == "thumb")
            {
                addBone(pfx + digit + "1", true, true, true);
                addBone(pfx + digit + "2", false, true, false);
                addBone(pfx + digit + "3", false, true, false);
            }
            else
            {
                addBone(pfx + digit + "1", false, true, true);
                addBone(pfx + digit + "2", false, false, true);
                addBone(pfx + digit + "3", false, false, true);
            }
        }
    }
    else if (joint == "head" || joint == "head_top" || joint == "nose" || joint == "chin"
        || joint == "cheekbone" || joint == "ear_l" || joint == "ear_r"
        || joint == "eye_l" || joint == "eye_r" || joint == "brow")
    {
        addBone("head", true, true, true);
        addBone("neck2", true, true, true);
        addBone("neck1", true, true, true);
    }
    else if (joint == "r_shoulder" || joint == "l_shoulder")
    {
        addBone(joint, false, true, true);
    }
    else if (joint == "chest" || joint == "neck_base")
    {
        addBone("spine3", true, true, true);
        addBone("spine4", true, true, true);
        addBone("spine2", true, true, true);
        addBone("spine1", true, true, true);
    }
    else if (joint == "hip" || joint == "l_hip" || joint == "r_hip")
    {
        addBone("hip", true, true, true);
    }
    else if (joint == "l_toe" || joint == "r_toe")
    {
        const QString pfx = joint.startsWith("l_") ? QStringLiteral("l_") : QStringLiteral("r_");
        addBone(pfx + "foot", true, true, true);
        addBone(pfx + "toes", true, false, false);
    }

    if (dofs.isEmpty())
    {
        return QJsonObject{{"ok", false}, {"error", QString("No direct 3D controls for landmark '%1'.").arg(joint)}};
    }

    QHash<DzFloatProperty*, double> prior;
    for (DzFloatProperty* p : dofs)
    {
        prior.insert(p, p->getValue());
    }

    auto evalNudge = [&]() -> double {
        DzVec3 ws;
        double u = 0.0;
        double v = 0.0;
        double d = 0.0;
        if (!LandmarkAtlas::world(skel, joint, cam->getWSPos(), ws) || !proj.projectPoint(ws, u, v, d))
        {
            return 1e9;
        }
        const double du = (u - targetU) * 120.0;
        const double dv = (v - targetV) * 120.0;
        double cost = (du * du + dv * dv);
        for (const SoftAnchor& a : anchors)
        {
            DzVec3 aws;
            double au = 0.0;
            double av = 0.0;
            double ad = 0.0;
            if (LandmarkAtlas::world(skel, a.name, cam->getWSPos(), aws) && proj.projectPoint(aws, au, av, ad))
            {
                const double adu = (au - a.u) * 120.0;
                const double adv = (av - a.v) * 120.0;
                cost += a.w * (adu * adu + adv * adv);
            }
        }
        for (DzFloatProperty* p : dofs)
        {
            const double delta = static_cast<double>(p->getValue()) - prior.value(p, 0.0);
            cost += 0.012 * delta * delta;
        }
        return cost;
    };

    if (dzUndoStack)
    {
        dzUndoStack->beginHold();
    }

    double bestCost = evalNudge();
    if (isTip)
    {
        // Explore forearm twist x wrist tilt jointly when tilting a hand in screen space.
        const QString pfx = joint.startsWith("l_") ? QStringLiteral("l_") : QStringLiteral("r_");
        DzBone* fArm = findBone(skel, pfx + "forearm");
        DzBone* handB = findBone(skel, pfx + "hand");
        DzFloatProperty* fx = fArm ? fArm->getXRotControl() : nullptr;
        DzFloatProperty* hz = handB ? handB->getZRotControl() : nullptr;
        if (fx && hz)
        {
            const float baseFx = fx->getValue();
            const float baseHz = hz->getValue();
            float bestFx = baseFx;
            float bestHz = baseHz;
            const float minFx = (fx->getMin() < fx->getMax()) ? static_cast<float>(fx->getMin()) : -90.0f;
            const float maxFx = (fx->getMin() < fx->getMax()) ? static_cast<float>(fx->getMax()) : 80.0f;
            const float minHz = (hz->getMin() < hz->getMax()) ? static_cast<float>(hz->getMin()) : -80.0f;
            const float maxHz = (hz->getMin() < hz->getMax()) ? static_cast<float>(hz->getMax()) : 70.0f;
            const float df[5] = {-40.0f, -20.0f, 0.0f, 20.0f, 40.0f};
            const float dz[5] = {-36.0f, -18.0f, 0.0f, 18.0f, 36.0f};
            for (int fi = 0; fi < 5; ++fi)
            {
                const float cf = std::clamp(baseFx + df[fi], minFx, maxFx);
                fx->setValue(cf);
                for (int zi = 0; zi < 5; ++zi)
                {
                    const float cz = std::clamp(baseHz + dz[zi], minHz, maxHz);
                    hz->setValue(cz);
                    skel->update();
                    const double c = evalNudge();
                    if (c < bestCost)
                    {
                        bestCost = c;
                        bestFx = cf;
                        bestHz = cz;
                    }
                }
            }
            fx->setValue(bestFx);
            hz->setValue(bestHz);
            skel->update();
        }
    }

    const float scales[4] = {10.0f, 4.0f, 1.5f, 0.5f};
    for (int s = 0; s < 4; ++s)
    {
        const float step = scales[s];
        for (int sweep = 0; sweep < 3; ++sweep)
        {
            bool improved = false;
            for (DzFloatProperty* prop : dofs)
            {
                const float cur = prop->getValue();
                const float minV = prop->getMin();
                const float maxV = prop->getMax();
                const bool hasBounds = (minV < maxV);
                bool accepted = false;
                for (int dir = 0; dir < 2; ++dir)
                {
                    float cand = cur + (dir == 0 ? step : -step);
                    if (hasBounds)
                    {
                        cand = std::clamp(cand, minV, maxV);
                    }
                    if (std::abs(cand - cur) < 1e-3f)
                    {
                        continue;
                    }
                    prop->setValue(cand);
                    skel->update();
                    const double c = evalNudge();
                    if (c + 1e-5 < bestCost)
                    {
                        bestCost = c;
                        improved = true;
                        accepted = true;
                        break;
                    }
                }
                if (!accepted)
                {
                    prop->setValue(cur);
                    skel->update();
                }
            }
            if (!improved)
            {
                break;
            }
        }
    }

    QJsonObject applied;
    for (const QString& bName : affectedBones)
    {
        if (DzBone* b = findBone(skel, bName))
        {
            clampBoneRotationsToLimits(b, true);
            applied[bName] = boneRotJson(b);
        }
    }
    skel->update();
    if (dzUndoStack)
    {
        dzUndoStack->accept("Sketch2Pose: 3D Joint Nudge");
    }
    dzScene->update();
    return QJsonObject{
        {"ok", true},
        {"landmark", joint},
        {"applied", applied}
    };
}
