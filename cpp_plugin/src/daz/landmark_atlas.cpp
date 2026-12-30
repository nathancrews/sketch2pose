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

#include "daz/landmark_atlas.h"

#include <QHash>
#include <QJsonArray>
#include <QList>
#include <QPointer>

#include <algorithm>
#include <cmath>
#include <vector>

#include "dzbone.h"
#include "dzfigure.h"
#include "dzfloatproperty.h"
#include "dzgeometry.h"
#include "dzmatrix3.h"
#include "dzobject.h"
#include "dzquat.h"
#include "dzscene.h"
#include "dzshape.h"
#include "dzskeleton.h"
#include "dzvertexmesh.h"

namespace {

struct AtlasEntry
{
    QPointer<DzBone> boneRef;
    QString bone;
    double lx = 0.0;
    double ly = 0.0;
    double lz = 0.0;
    bool fromMesh = false;
};

struct Calibration
{
    QPointer<DzSkeleton> owner;
    QHash<QString, AtlasEntry> entries;
    QJsonObject report;
};

QHash<const DzSkeleton*, Calibration>& store()
{
    static QHash<const DzSkeleton*, Calibration> s;
    return s;
}

// Figure frame: x = figure-left, y = up, z = forward (all measured in cm with figure scale applied).
struct Frame
{
    DzVec3 o;
    DzVec3 x;
    DzVec3 y;
    DzVec3 z;
};

DzVec3 toFrame(const Frame& f, const DzVec3& ws)
{
    const DzVec3 d = ws - f.o;
    return DzVec3(d.dot(f.x), d.dot(f.y), d.dot(f.z));
}

DzVec3 fromFrame(const Frame& f, const DzVec3& p)
{
    return f.o + f.x * p.m_x + f.y * p.m_y + f.z * p.m_z;
}

DzBone* boneByName(const QHash<QString, DzBone*>& bones, const QString& name)
{
    return bones.value(name, nullptr);
}

QJsonArray vecArr(const DzVec3& v)
{
    return QJsonArray{std::round(v.m_x * 100.0) / 100.0, std::round(v.m_y * 100.0) / 100.0, std::round(v.m_z * 100.0) / 100.0};
}

void attach(
    Calibration& cal,
    const QString& name,
    DzBone* bone,
    const Frame& frame,
    const DzVec3& landmarkFrameXYZ,
    bool fromMesh)
{
    if (!bone)
    {
        return;
    }
    const DzVec3 ws = fromFrame(frame, landmarkFrameXYZ);
    const DzVec3 d = ws - bone->getWSPos();
    const DzQuat q = bone->getWSRot();
    AtlasEntry e;
    e.boneRef = bone;
    e.bone = bone->getName();
    e.lx = d.dot(q.getXAxis());
    e.ly = d.dot(q.getYAxis());
    e.lz = d.dot(q.getZAxis());
    e.fromMesh = fromMesh;
    cal.entries.insert(name, e);
    cal.report.insert(name, QJsonObject{
        {"bone", e.bone},
        {"local_cm", QJsonArray{std::round(e.lx * 100.0) / 100.0, std::round(e.ly * 100.0) / 100.0, std::round(e.lz * 100.0) / 100.0}},
        {"restFrame_cm", vecArr(landmarkFrameXYZ)},
        {"source", fromMesh ? "mesh" : "bone"}
    });
}

} // namespace

QStringList LandmarkAtlas::names()
{
    QStringList out{
        "head_top", "head_center", "nose", "chin", "cheekbone_l", "cheekbone_r", "ear_l", "ear_r", "eye_l", "eye_r", "brow",
        "neck", "chest", "hip", "l_hip", "r_hip",
        "l_shoulder", "l_elbow", "l_wrist", "r_shoulder", "r_elbow", "r_wrist",
        "l_knee", "l_ankle", "l_toe", "r_knee", "r_ankle", "r_toe"
    };
    for (const QString side : {QStringLiteral("l"), QStringLiteral("r")})
    {
        for (const QString digit : {QStringLiteral("thumb"), QStringLiteral("index"), QStringLiteral("mid"),
                                    QStringLiteral("ring"), QStringLiteral("pinky")})
        {
            out.append(QString("%1_%2_tip").arg(side, digit));
        }
    }
    return out;
}

QString LandmarkAtlas::canonicalKeypointName(const QString& keypointName)
{
    const QString k = keypointName.trimmed().toLower();
    if (k == "l_eye" || k == "r_eye" || k == "l_ear" || k == "r_ear")
    {
        return k.mid(2) + "_" + k.left(1);
    }
    if (k == "forehead")
    {
        return QStringLiteral("brow");
    }
    if (k == "neck")
    {
        return QStringLiteral("neck_base");
    }
    if (k == "pelvis" || k == "pelvis_center")
    {
        return QStringLiteral("hip");
    }
    if (k == "sternum")
    {
        return QStringLiteral("chest");
    }
    if (k == "r_fingertip" || k == "r_finger_tip" || k == "r_middle_tip")
    {
        return QStringLiteral("r_mid_tip");
    }
    if (k == "l_fingertip" || k == "l_finger_tip" || k == "l_middle_tip")
    {
        return QStringLiteral("l_mid_tip");
    }
    return k;
}

QString LandmarkAtlas::resolveAlias(const QString& keypointName)
{
    const QString k = canonicalKeypointName(keypointName);
    if (k == "head")
    {
        return QStringLiteral("head_center");
    }
    if (k == "neck_base")
    {
        return QStringLiteral("neck");
    }
    return k;
}

bool LandmarkAtlas::isCalibrated(const DzSkeleton* skel)
{
    if (!skel || !store().contains(skel))
    {
        return false;
    }
    return store().value(skel).owner.data() == skel;
}

QJsonObject LandmarkAtlas::lastReport(const DzSkeleton* skel)
{
    return isCalibrated(skel) ? store().value(skel).report : QJsonObject();
}

bool LandmarkAtlas::ensureCalibrated(DzSkeleton* skel)
{
    if (!skel)
    {
        return false;
    }
    if (isCalibrated(skel))
    {
        return true;
    }
    QJsonObject rep;
    return calibrate(skel, &rep);
}

bool LandmarkAtlas::calibrate(DzSkeleton* skel, QJsonObject* reportOut)
{
    QJsonObject fail;
    if (!skel)
    {
        fail["ok"] = false;
        fail["error"] = "No skeleton.";
        if (reportOut)
        {
            *reportOut = fail;
        }
        return false;
    }

    QHash<QString, DzBone*> bones;
    const DzBoneList all = skel->getAllBones();
    for (DzBone* b : all)
    {
        if (b)
        {
            bones.insert(b->getName(), b);
        }
    }

    // Save rotations, zero them (rest pose), measure, then restore.
    struct Saved
    {
        DzBone* bone;
        float rx;
        float ry;
        float rz;
    };
    std::vector<Saved> saved;
    saved.reserve(static_cast<size_t>(all.size()));
    for (DzBone* b : all)
    {
        if (!b)
        {
            continue;
        }
        saved.push_back({
            b,
            static_cast<float>(b->getXRotControl()->getValue()),
            static_cast<float>(b->getYRotControl()->getValue()),
            static_cast<float>(b->getZRotControl()->getValue())
        });
        b->getXRotControl()->setValue(0.0f);
        b->getYRotControl()->setValue(0.0f);
        b->getZRotControl()->setValue(0.0f);
    }
    skel->update();
    if (dzScene)
    {
        dzScene->update();
    }

    auto restore = [&]() {
        for (const Saved& s : saved)
        {
            s.bone->getXRotControl()->setValue(s.rx);
            s.bone->getYRotControl()->setValue(s.ry);
            s.bone->getZRotControl()->setValue(s.rz);
        }
        skel->update();
        if (dzScene)
        {
            dzScene->update();
        }
    };

    Calibration cal;
    cal.owner = skel;

    Frame frame;
    frame.o = skel->getWSPos();
    const DzQuat skelRot = skel->getWSRot();
    frame.x = skelRot.getXAxis();
    frame.y = skelRot.getYAxis();
    frame.z = skelRot.getZAxis();
    frame.x.normalize();
    frame.y.normalize();
    frame.z.normalize();

    auto bonePosF = [&](const QString& n, DzVec3& out) -> bool {
        DzBone* b = boneByName(bones, n);
        if (!b)
        {
            return false;
        }
        out = toFrame(frame, b->getWSPos());
        return true;
    };

    DzBone* headBone = boneByName(bones, "head");
    DzBone* spine4 = boneByName(bones, "spine4");
    if (!spine4)
    {
        spine4 = boneByName(bones, "spine3");
    }
    DzBone* neckBone = boneByName(bones, "neck1");
    DzBone* hipBone = boneByName(bones, "hip");
    DzVec3 headF;
    if (!headBone || !bonePosF("head", headF))
    {
        restore();
        fail["ok"] = false;
        fail["error"] = "Skeleton has no 'head' bone (not a Genesis figure?).";
        if (reportOut)
        {
            *reportOut = fail;
        }
        return false;
    }

    // Collect mesh vertices in the figure frame (rest pose).
    std::vector<DzVec3> verts;
    bool haveMesh = false;
    if (DzFigure* fig = qobject_cast<DzFigure*>(skel))
    {
        if (DzObject* obj = fig->getObject())
        {
            obj->invalidateCache();
            skel->update(true);
            DzVertexMesh* mesh = obj->getCachedGeom();
            if (!mesh)
            {
                if (DzShape* shape = obj->getCurrentShape())
                {
                    mesh = qobject_cast<DzVertexMesh*>(shape->getGeometry());
                }
            }
            if (mesh && mesh->getNumVertices() > 100)
            {
                const DzMatrix3 sc = skel->getWSScale();
                const int n = mesh->getNumVertices();
                DzPnt3* p = mesh->getVerticesPtr();
                verts.reserve(static_cast<size_t>(n));
                for (int i = 0; i < n; ++i)
                {
                    verts.push_back(sc.multVec(DzVec3(p[i])));
                }
                haveMesh = true;
            }
        }
    }

    // Mesh consistency: every key joint origin must lie close to the mesh surface/volume in rest pose.
    double maxGap = 0.0;
    QJsonObject probeGaps;
    bool meshTrusted = haveMesh;
    if (haveMesh)
    {
        // Thin structures only: an interior joint origin (spine, shin) is legitimately far from the skin.
        const char* probe[] = {"head", "neck1", "l_forearm", "r_forearm", "l_hand", "r_hand"};
        for (const char* pn : probe)
        {
            DzVec3 pf;
            if (!bonePosF(pn, pf))
            {
                continue;
            }
            double best = 1e9;
            for (const DzVec3& v : verts)
            {
                const double dx = v.m_x - pf.m_x;
                const double dy = v.m_y - pf.m_y;
                const double dz = v.m_z - pf.m_z;
                best = std::min(best, dx * dx + dy * dy + dz * dz);
            }
            maxGap = std::max(maxGap, std::sqrt(best));
            probeGaps[pn] = std::round(std::sqrt(best) * 100.0) / 100.0;
        }
        if (maxGap > 8.0)
        {
            meshTrusted = false;
        }
    }

    cal.report["meshVertices"] = static_cast<int>(verts.size());
    cal.report["meshTrusted"] = meshTrusted;
    cal.report["meshMaxBoneGapCm"] = std::round(maxGap * 100.0) / 100.0;
    cal.report["meshProbeGapsCm"] = probeGaps;
    if (haveMesh)
    {
        DzVec3 lo = verts[0];
        DzVec3 hi = verts[0];
        for (const DzVec3& v : verts)
        {
            lo = DzVec3(std::min(lo.m_x, v.m_x), std::min(lo.m_y, v.m_y), std::min(lo.m_z, v.m_z));
            hi = DzVec3(std::max(hi.m_x, v.m_x), std::max(hi.m_y, v.m_y), std::max(hi.m_z, v.m_z));
        }
        cal.report["meshBoundsMinCm"] = vecArr(lo);
        cal.report["meshBoundsMaxCm"] = vecArr(hi);
    }

    // --- Joint landmarks (bone origins) ---
    struct JointMap
    {
        const char* landmark;
        const char* bone;
    };
    const JointMap joints[] = {
        {"l_shoulder", "l_upperarm"}, {"l_elbow", "l_forearm"}, {"l_wrist", "l_hand"},
        {"r_shoulder", "r_upperarm"}, {"r_elbow", "r_forearm"}, {"r_wrist", "r_hand"},
        {"l_knee", "l_shin"}, {"l_ankle", "l_foot"}, {"r_knee", "r_shin"}, {"r_ankle", "r_foot"},
        {"hip", "pelvis"}, {"neck", "neck1"},
        {"l_hip", "l_thigh"}, {"r_hip", "r_thigh"}, {"eye_l", "l_eye"}, {"eye_r", "r_eye"}
    };
    for (const JointMap& jm : joints)
    {
        DzVec3 pf;
        if (bonePosF(jm.bone, pf))
        {
            attach(cal, jm.landmark, boneByName(bones, jm.bone), frame, pf, false);
        }
    }
    if (!cal.entries.contains("hip"))
    {
        DzVec3 hp;
        if (bonePosF("hip", hp))
        {
            attach(cal, "hip", hipBone, frame, hp, false);
        }
    }

    // --- Chest: midpoint of shoulder joints, lowered and pushed forward to the upper sternum ---
    {
        DzVec3 ls;
        DzVec3 rs;
        if (spine4 && bonePosF("l_upperarm", ls) && bonePosF("r_upperarm", rs))
        {
            DzVec3 c((ls.m_x + rs.m_x) * 0.5f, (ls.m_y + rs.m_y) * 0.5f - 5.5f, (ls.m_z + rs.m_z) * 0.5f + 6.5f);
            attach(cal, "chest", spine4, frame, c, false);
        }
    }

    // --- Head landmarks ---
    DzVec3 headTop(headF.m_x, headF.m_y + 20.0f, headF.m_z);
    DzVec3 nose(headF.m_x, headF.m_y + 6.5f, headF.m_z + 10.5f);
    DzVec3 chin(headF.m_x, headF.m_y - 1.5f, headF.m_z + 8.5f);
    DzVec3 cheekL(headF.m_x + 6.5f, headF.m_y + 5.0f, headF.m_z + 6.0f);
    DzVec3 cheekR(headF.m_x - 6.5f, headF.m_y + 5.0f, headF.m_z + 6.0f);
    DzVec3 earL(headF.m_x + 7.5f, headF.m_y + 3.0f, headF.m_z);
    DzVec3 earR(headF.m_x - 7.5f, headF.m_y + 3.0f, headF.m_z);
    DzVec3 brow(headF.m_x, headF.m_y + 6.0f, headF.m_z + 9.0f);
    bool headFromMesh = false;
    if (meshTrusted)
    {
        double topY = -1e9;
        int topIdx = -1;
        for (size_t i = 0; i < verts.size(); ++i)
        {
            const DzVec3& v = verts[i];
            if (v.m_y > headF.m_y && std::abs(v.m_x - headF.m_x) < 14.0 && v.m_y > topY)
            {
                topY = v.m_y;
                topIdx = static_cast<int>(i);
            }
        }
        if (topIdx >= 0)
        {
            // Average the top crown vertices so head_top is centered on the skull apex rather than back/side bumps.
            DzVec3 crownSum(0.0f, 0.0f, 0.0f);
            int crownCnt = 0;
            for (size_t i = 0; i < verts.size(); ++i)
            {
                const DzVec3& v = verts[i];
                if (v.m_y >= topY - 0.45 && std::abs(v.m_x - headF.m_x) < 4.0)
                {
                    crownSum += v;
                    ++crownCnt;
                }
            }
            headTop = (crownCnt > 0)
                ? (crownSum * (1.0f / static_cast<float>(crownCnt)))
                : verts[static_cast<size_t>(topIdx)];

            double bestZ = -1e9;
            int noseIdx = -1;
            for (size_t i = 0; i < verts.size(); ++i)
            {
                const DzVec3& v = verts[i];
                // Restrict nose search below the brow/glabella so it locks onto the tip of the nose.
                if (std::abs(v.m_x - headF.m_x) < 1.2 && v.m_y > headF.m_y + 1.0 && v.m_y < headF.m_y + 7.5
                    && v.m_z > headF.m_z && v.m_z > bestZ)
                {
                    bestZ = v.m_z;
                    noseIdx = static_cast<int>(i);
                }
            }
            if (noseIdx >= 0)
            {
                nose = verts[static_cast<size_t>(noseIdx)];
                double bestChinScore = -1e9;
                int chinIdx = -1;
                for (size_t i = 0; i < verts.size(); ++i)
                {
                    const DzVec3& v = verts[i];
                    if (std::abs(v.m_x - headF.m_x) < 1.4 && v.m_z > nose.m_z - 3.5
                        && v.m_y < nose.m_y - 4.5 && v.m_y > nose.m_y - 9.5)
                    {
                        const double scChin = v.m_z * 0.4 - v.m_y;
                        if (scChin > bestChinScore)
                        {
                            bestChinScore = scChin;
                            chinIdx = static_cast<int>(i);
                        }
                    }
                }
                if (chinIdx >= 0)
                {
                    chin = verts[static_cast<size_t>(chinIdx)];
                }
                const double eyeY = nose.m_y + 2.5;
                for (int side = -1; side <= 1; side += 2)
                {
                    double bestX = 0.0;
                    int idx = -1;
                    for (size_t i = 0; i < verts.size(); ++i)
                    {
                        const DzVec3& v = verts[i];
                        const double sx = side * (v.m_x - headF.m_x);
                        if (std::abs(v.m_y - eyeY) < 1.2 && sx > 0.0 && v.m_z > nose.m_z - 7.0 && v.m_z < nose.m_z - 2.0 && sx > bestX)
                        {
                            bestX = sx;
                            idx = static_cast<int>(i);
                        }
                    }
                    if (idx >= 0)
                    {
                        (side > 0 ? cheekL : cheekR) = verts[static_cast<size_t>(idx)];
                    }
                }
                headFromMesh = true;
                for (int side = -1; side <= 1; side += 2)
                {
                    double bestX = 0.0;
                    int idx = -1;
                    for (size_t i = 0; i < verts.size(); ++i)
                    {
                        const DzVec3& v = verts[i];
                        const double sx = side * (v.m_x - headF.m_x);
                        if (v.m_y > nose.m_y && v.m_y < nose.m_y + 6.0 && v.m_z > headF.m_z - 3.0 && v.m_z < headF.m_z + 4.0 && sx > bestX)
                        {
                            bestX = sx;
                            idx = static_cast<int>(i);
                        }
                    }
                    if (idx >= 0)
                    {
                        (side > 0 ? earL : earR) = verts[static_cast<size_t>(idx)];
                    }
                }
                double browZ = -1e9;
                int browIdx = -1;
                for (size_t i = 0; i < verts.size(); ++i)
                {
                    const DzVec3& v = verts[i];
                    if (std::abs(v.m_x - headF.m_x) < 1.8 && v.m_y > nose.m_y + 3.0 && v.m_y < nose.m_y + 9.0
                        && v.m_z > headF.m_z && v.m_z > browZ)
                    {
                        browZ = v.m_z;
                        browIdx = static_cast<int>(i);
                    }
                }
                if (browIdx >= 0)
                {
                    brow = verts[static_cast<size_t>(browIdx)];
                }
            }
        }
    }
    const bool headMeshSane = headFromMesh
        && (headTop.m_y > headF.m_y + 12.0)
        && (nose.m_y > chin.m_y + 2.0)
        && (nose.m_z > headF.m_z + 4.0)
        && (std::abs(earR.m_x - headF.m_x) <= 11.5);
    if (!headMeshSane)
    {
        headTop = DzVec3(headF.m_x, headF.m_y + 20.0f, headF.m_z);
        nose = DzVec3(headF.m_x, headF.m_y + 6.5f, headF.m_z + 10.5f);
        chin = DzVec3(headF.m_x, headF.m_y - 1.5f, headF.m_z + 8.5f);
        cheekL = DzVec3(headF.m_x + 6.5f, headF.m_y + 5.0f, headF.m_z + 6.0f);
        cheekR = DzVec3(headF.m_x - 6.5f, headF.m_y + 5.0f, headF.m_z + 6.0f);
        earL = DzVec3(headF.m_x + 7.5f, headF.m_y + 3.0f, headF.m_z);
        earR = DzVec3(headF.m_x - 7.5f, headF.m_y + 3.0f, headF.m_z);
        brow = DzVec3(headF.m_x, headF.m_y + 6.0f, headF.m_z + 9.0f);
        headFromMesh = false;
    }
    const DzVec3 headCenter((headTop.m_x + chin.m_x) * 0.5f, (headTop.m_y + chin.m_y) * 0.5f, (headTop.m_z + chin.m_z) * 0.5f);
    attach(cal, "head_top", headBone, frame, headTop, headFromMesh);
    attach(cal, "head_center", headBone, frame, headCenter, headFromMesh);
    attach(cal, "nose", headBone, frame, nose, headFromMesh);
    attach(cal, "chin", headBone, frame, chin, headFromMesh);
    attach(cal, "cheekbone_l", headBone, frame, cheekL, headFromMesh);
    attach(cal, "cheekbone_r", headBone, frame, cheekR, headFromMesh);
    attach(cal, "ear_l", headBone, frame, earL, headFromMesh);
    attach(cal, "ear_r", headBone, frame, earR, headFromMesh);
    attach(cal, "brow", headBone, frame, brow, headFromMesh);

    // --- Fingertips ---
    for (const QString side : {QStringLiteral("l"), QStringLiteral("r")})
    {
        for (const QString digit : {QStringLiteral("thumb"), QStringLiteral("index"), QStringLiteral("mid"),
                                    QStringLiteral("ring"), QStringLiteral("pinky")})
        {
            const QString name3 = side + QStringLiteral("_") + digit + QStringLiteral("3");
            const QString name2 = side + QStringLiteral("_") + digit + QStringLiteral("2");
            DzBone* b3 = boneByName(bones, name3);
            DzVec3 p3;
            DzVec3 p2;
            if (!b3 || !bonePosF(name3, p3) || !bonePosF(name2, p2))
            {
                continue;
            }
            DzVec3 dir = p3 - p2;
            const double segLen = std::max(1.0, static_cast<double>(dir.length()));
            dir.normalize();
            DzVec3 tip = p3 + dir * static_cast<float>(segLen * 1.0);
            bool tipFromMesh = false;
            if (meshTrusted)
            {
                double best = -1e9;
                int idx = -1;
                int tipCandidates = 0;
                int nearVerts = 0;
                for (size_t i = 0; i < verts.size(); ++i)
                {
                    const DzVec3 rel = verts[i] - p3;
                    if (rel.length() < 6.0f)
                    {
                        ++nearVerts;
                    }
                    const double along = rel.dot(dir);
                    if (along < -0.5 || along > segLen * 3.0)
                    {
                        continue;
                    }
                    const DzVec3 lat = rel - dir * static_cast<float>(along);
                    if (lat.length() < 2.2)
                    {
                        ++tipCandidates;
                        if (along > best)
                        {
                            best = along;
                            idx = static_cast<int>(i);
                        }
                    }
                }
                cal.report[QString("tipCandidates_%1_%2").arg(side, digit)] = tipCandidates;
                cal.report[QString("tipNearVerts_%1_%2").arg(side, digit)] = nearVerts;
                if (idx >= 0)
                {
                    tip = verts[static_cast<size_t>(idx)];
                    tipFromMesh = true;
                }
            }
            attach(cal, QString("%1_%2_tip").arg(side, digit), b3, frame, tip, tipFromMesh);
        }
    }

    // --- Toes: most forward vertex near each foot ---
    for (const QString side : {QStringLiteral("l"), QStringLiteral("r")})
    {
        DzBone* foot = boneByName(bones, side + "_foot");
        DzVec3 ff;
        if (!foot || !bonePosF(side + "_foot", ff))
        {
            continue;
        }
        DzVec3 toe(ff.m_x, ff.m_y - 3.0f, ff.m_z + 18.0f);
        bool toeFromMesh = false;
        if (meshTrusted)
        {
            double bestZ = -1e9;
            int idx = -1;
            for (size_t i = 0; i < verts.size(); ++i)
            {
                const DzVec3& v = verts[i];
                if (std::abs(v.m_x - ff.m_x) < 7.0 && v.m_y < ff.m_y + 3.0 && v.m_y > ff.m_y - 12.0
                    && v.m_z > ff.m_z && v.m_z < ff.m_z + 30.0 && v.m_z > bestZ)
                {
                    bestZ = v.m_z;
                    idx = static_cast<int>(i);
                }
            }
            if (idx >= 0)
            {
                toe = verts[static_cast<size_t>(idx)];
                toeFromMesh = true;
            }
        }
        attach(cal, side + "_toe", foot, frame, toe, toeFromMesh);
    }

    // Frame sanity checks: figure-left must be +x, forward must be +z.
    DzVec3 lsF;
    DzVec3 rsF;
    bonePosF("l_upperarm", lsF);
    bonePosF("r_upperarm", rsF);
    cal.report["frameCheck"] = QJsonObject{
        {"leftShoulderX_cm", std::round(lsF.m_x * 100.0) / 100.0},
        {"rightShoulderX_cm", std::round(rsF.m_x * 100.0) / 100.0},
        {"noseForwardOfHeadOrigin_cm", std::round((nose.m_z - headF.m_z) * 100.0) / 100.0},
        {"headTopAboveHeadOrigin_cm", std::round((headTop.m_y - headF.m_y) * 100.0) / 100.0},
        {"chinBelowNose_cm", std::round((nose.m_y - chin.m_y) * 100.0) / 100.0},
        {"leftIsPlusX", lsF.m_x > rsF.m_x}
    };
    cal.report["ok"] = true;
    cal.report["landmarkCount"] = static_cast<int>(cal.entries.size());
    cal.report["headLandmarksFromMesh"] = headFromMesh;
    Q_UNUSED(neckBone);
    Q_UNUSED(hipBone);

    restore();

    store().insert(skel, cal);
    if (reportOut)
    {
        *reportOut = cal.report;
    }
    return true;
}

bool LandmarkAtlas::world(DzSkeleton* skel, const QString& name, const DzVec3& camPos, DzVec3& out)
{
    if (!skel || !ensureCalibrated(skel))
    {
        return false;
    }
    const Calibration& cal = store().value(skel);

    QString key = resolveAlias(name);
    if (key == "cheekbone" || key == "ear" || key == "eye")
    {
        // Choose the left/right landmark on the side nearer the camera.
        DzVec3 a;
        DzVec3 b;
        if (!world(skel, key + "_l", camPos, a) || !world(skel, key + "_r", camPos, b))
        {
            return false;
        }
        out = ((a - camPos).length() <= (b - camPos).length()) ? a : b;
        return true;
    }

    const auto it = cal.entries.constFind(key);
    if (it == cal.entries.constEnd())
    {
        return false;
    }
    DzBone* bone = it->boneRef.data();
    if (!bone)
    {
        return false;
    }
    const DzQuat q = bone->getWSRot();
    out = bone->getWSPos()
        + q.getXAxis() * static_cast<float>(it->lx)
        + q.getYAxis() * static_cast<float>(it->ly)
        + q.getZAxis() * static_cast<float>(it->lz);
    return true;
}
