#include "editor/GizmoController.hpp"
#include <algorithm>
#include <cmath>

namespace sos::editor {
namespace {

/// Closest parameter `s` along line (lineOrigin + lineDir * s) to ray (rayOrigin + rayDir * t).
bool rayToAxisParam(const Ray &ray, Vec3 lineOrigin, Vec3 lineDir, double &outS,
                    double &outDistSq) {
    Vec3 w0 = ray.origin - lineOrigin;
    double a = dot(ray.direction, ray.direction);
    double b = dot(ray.direction, lineDir);
    double c = dot(lineDir, lineDir);
    double d = dot(ray.direction, w0);
    double e = dot(lineDir, w0);
    double denom = a * c - b * b;
    if (std::abs(denom) < 1e-8)
        return false;
    double t = std::max(0.0, (b * e - c * d) / denom);
    double s = (a * e - b * d) / denom;
    Vec3 pRay = ray.origin + ray.direction * float(t);
    Vec3 pLine = lineOrigin + lineDir * float(s);
    Vec3 diff = pRay - pLine;
    outS = s;
    outDistSq = dot(diff, diff);
    return true;
}

bool rayPlaneIntersect(const Ray &ray, Vec3 planeOrigin, Vec3 planeNormal, Vec3 &outHit) {
    double denom = dot(ray.direction, planeNormal);
    if (std::abs(denom) < 1e-6)
        return false;
    double t = dot(planeOrigin - ray.origin, planeNormal) / denom;
    if (t < 0.0)
        return false;
    outHit = ray.origin + ray.direction * float(t);
    return true;
}

double snapValue(double v, double step) {
    return step > 1e-6 ? std::round(v / step) * step : v;
}

Vec3 handleColor(int axis, bool highlighted) {
    if (highlighted)
        return {1.0, 0.92, 0.32};
    if (axis == 0)
        return {0.92, 0.24, 0.24};
    if (axis == 1)
        return {0.24, 0.84, 0.36};
    return {0.26, 0.56, 0.96};
}

} // namespace

void GizmoController::computeBasis(const WorldTransform &wt, GizmoSpace space, Vec3 outAxes[3]) {
    if (space == GizmoSpace::Local) {
        outAxes[0] = unit(wt.col0, {1, 0, 0});
        outAxes[1] = unit(wt.col1, {0, 1, 0});
        outAxes[2] = unit(wt.col2, {0, 0, 1});
    } else {
        outAxes[0] = {1, 0, 0};
        outAxes[1] = {0, 1, 0};
        outAxes[2] = {0, 0, 1};
    }
}

double GizmoController::gizmoScale(Vec3 origin, Vec3 camPos) {
    return std::clamp(length(origin - camPos) * 0.16, 0.25, 25.0);
}

GizmoHandle GizmoController::hitTest(const Scene &scene, const EditorState &state,
                                     const EditorCamera &cam, double localX, double localY,
                                     const FrameSize &vpFrame) {
    hovered_ = GizmoHandle::None;
    if (state.tool == GizmoTool::Select || state.selectedId == 0)
        return GizmoHandle::None;
    Entity e = scene.find(state.selectedId);
    if (!e)
        return GizmoHandle::None;

    WorldTransform wt = scene.worldTransform(e, false);
    Vec3 origin = wt.position;
    Vec3 axes[3];
    computeBasis(wt, state.space, axes);
    double s = gizmoScale(origin, cam.camera().position);
    Ray r = cam.screenToWorldRay(localX, localY, vpFrame);

    if (state.tool == GizmoTool::Scale) {
        // Uniform center cube priority
        Vec3 hit{};
        if (rayPlaneIntersect(r, origin, unit(cam.camera().position - origin), hit)) {
            if (length(hit - origin) <= s * 0.16) {
                hovered_ = GizmoHandle::UniformScale;
                return hovered_;
            }
        }
    }

    if (state.tool == GizmoTool::Translate) {
        // Test 3 planar squares (XY, XZ, YZ)
        struct PlaneTest {
            GizmoHandle h;
            int u, v, n;
        };
        const PlaneTest planes[3] = {
            {GizmoHandle::PlaneXY, 0, 1, 2},
            {GizmoHandle::PlaneXZ, 0, 2, 1},
            {GizmoHandle::PlaneYZ, 1, 2, 0},
        };
        double bestDist = 1e18;
        for (const auto &pt : planes) {
            Vec3 hit{};
            if (rayPlaneIntersect(r, origin, axes[pt.n], hit)) {
                Vec3 rel = hit - origin;
                double cu = dot(rel, axes[pt.u]) / s;
                double cv = dot(rel, axes[pt.v]) / s;
                if (cu >= 0.22 && cu <= 0.52 && cv >= 0.22 && cv <= 0.52) {
                    double d = length(hit - r.origin);
                    if (d < bestDist) {
                        bestDist = d;
                        hovered_ = pt.h;
                    }
                }
            }
        }
        if (hovered_ != GizmoHandle::None)
            return hovered_;
    }

    if (state.tool == GizmoTool::Translate || state.tool == GizmoTool::Scale) {
        double bestD2 = (s * 0.14) * (s * 0.14);
        const GizmoHandle handles[3] = {GizmoHandle::AxisX, GizmoHandle::AxisY, GizmoHandle::AxisZ};
        for (int i = 0; i < 3; ++i) {
            double param = 0.0, d2 = 0.0;
            if (rayToAxisParam(r, origin, axes[i], param, d2)) {
                if (param >= 0.08 * s && param <= 1.24 * s && d2 < bestD2) {
                    bestD2 = d2;
                    hovered_ = handles[i];
                }
            }
        }
        return hovered_;
    }

    if (state.tool == GizmoTool::Rotate) {
        const double ringR = s * 0.95;
        const double tol = s * 0.16;
        double bestErr = tol;
        const GizmoHandle handles[3] = {GizmoHandle::AxisX, GizmoHandle::AxisY, GizmoHandle::AxisZ};
        for (int i = 0; i < 3; ++i) {
            Vec3 hit{};
            if (rayPlaneIntersect(r, origin, axes[i], hit)) {
                double rad = length(hit - origin);
                double err = std::abs(rad - ringR);
                if (err < bestErr) {
                    bestErr = err;
                    hovered_ = handles[i];
                }
            }
        }
    }
    return hovered_;
}

bool GizmoController::beginDrag(const Scene &scene, const EditorState &state,
                                const EditorCamera &cam, double localX, double localY,
                                const FrameSize &vpFrame) {
    GizmoHandle h = hitTest(scene, state, cam, localX, localY, vpFrame);
    if (h == GizmoHandle::None)
        return false;
    Entity e = scene.find(state.selectedId);
    if (!e)
        return false;

    active_ = h;
    dragEntityId_ = e.uuid();
    beforeTransform_ = e.transform();
    WorldTransform wt = scene.worldTransform(e, false);
    dragOrigin_ = wt.position;
    computeBasis(wt, state.space, dragAxes_);
    dragStartMouseX_ = localX;
    dragChanged_ = false;

    Ray r = cam.screenToWorldRay(localX, localY, vpFrame);
    if (h == GizmoHandle::AxisX || h == GizmoHandle::AxisY || h == GizmoHandle::AxisZ) {
        int idx = (h == GizmoHandle::AxisX) ? 0 : (h == GizmoHandle::AxisY ? 1 : 2);
        if (state.tool == GizmoTool::Rotate) {
            dragPlaneNormal_ = dragAxes_[idx];
            Vec3 hit{};
            if (rayPlaneIntersect(r, dragOrigin_, dragPlaneNormal_, hit)) {
                Vec3 u = dragAxes_[(idx + 1) % 3];
                Vec3 v = dragAxes_[(idx + 2) % 3];
                Vec3 rel = unit(hit - dragOrigin_, u);
                dragStartAngle_ = std::atan2(dot(rel, v), dot(rel, u));
            }
        } else {
            double d2 = 0.0;
            rayToAxisParam(r, dragOrigin_, dragAxes_[idx], dragStartAxisT_, d2);
        }
    } else if (h == GizmoHandle::PlaneXY || h == GizmoHandle::PlaneXZ ||
               h == GizmoHandle::PlaneYZ) {
        int nIdx = (h == GizmoHandle::PlaneXY) ? 2 : (h == GizmoHandle::PlaneXZ ? 1 : 0);
        dragPlaneNormal_ = dragAxes_[nIdx];
        rayPlaneIntersect(r, dragOrigin_, dragPlaneNormal_, dragStartHit_);
    }
    return true;
}

void GizmoController::updateDrag(Scene &scene, const EditorState &state, const EditorCamera &cam,
                                 double localX, double localY, const FrameSize &vpFrame) {
    if (active_ == GizmoHandle::None)
        return;
    Entity e = scene.find(dragEntityId_);
    if (!e) {
        active_ = GizmoHandle::None;
        return;
    }

    Ray r = cam.screenToWorldRay(localX, localY, vpFrame);
    TransformComponent next = beforeTransform_;

    if (state.tool == GizmoTool::Translate) {
        Vec3 worldDelta{};
        if (active_ == GizmoHandle::AxisX || active_ == GizmoHandle::AxisY ||
            active_ == GizmoHandle::AxisZ) {
            int idx = (active_ == GizmoHandle::AxisX) ? 0 : (active_ == GizmoHandle::AxisY ? 1 : 2);
            double curT = dragStartAxisT_, d2 = 0.0;
            if (rayToAxisParam(r, dragOrigin_, dragAxes_[idx], curT, d2)) {
                double delta = curT - dragStartAxisT_;
                if (state.snapEnabled)
                    delta = snapValue(delta, double(state.snapTranslate));
                worldDelta = dragAxes_[idx] * float(delta);
            }
        } else if (active_ == GizmoHandle::PlaneXY || active_ == GizmoHandle::PlaneXZ ||
                   active_ == GizmoHandle::PlaneYZ) {
            Vec3 hit{};
            if (rayPlaneIntersect(r, dragOrigin_, dragPlaneNormal_, hit)) {
                worldDelta = hit - dragStartHit_;
                if (state.snapEnabled) {
                    int uIdx = (active_ == GizmoHandle::PlaneYZ) ? 1 : 0;
                    int vIdx = (active_ == GizmoHandle::PlaneXY) ? 1 : 2;
                    double du = snapValue(dot(worldDelta, dragAxes_[uIdx]),
                                          double(state.snapTranslate));
                    double dv = snapValue(dot(worldDelta, dragAxes_[vIdx]),
                                          double(state.snapTranslate));
                    worldDelta = dragAxes_[uIdx] * float(du) + dragAxes_[vIdx] * float(dv);
                }
            }
        }
        Vec3 localDelta = worldDelta;
        if (e.parentId() != 0) {
            if (Entity p = scene.find(e.parentId())) {
                Mat4 invP = inverseAffine(scene.worldTransform(p, false).toMat4());
                localDelta = transformVector(invP, worldDelta);
            }
        }
        next.position = beforeTransform_.position + localDelta;
    } else if (state.tool == GizmoTool::Rotate) {
        int idx = (active_ == GizmoHandle::AxisX) ? 0 : (active_ == GizmoHandle::AxisY ? 1 : 2);
        Vec3 hit{};
        if (rayPlaneIntersect(r, dragOrigin_, dragPlaneNormal_, hit)) {
            Vec3 u = dragAxes_[(idx + 1) % 3];
            Vec3 v = dragAxes_[(idx + 2) % 3];
            Vec3 rel = unit(hit - dragOrigin_, u);
            double curAngle = std::atan2(dot(rel, v), dot(rel, u));
            double dTheta = std::remainder(curAngle - dragStartAngle_, 2.0 * pi);
            if (state.snapEnabled) {
                double stepRad = double(state.snapRotateDeg) * (pi / 180.0);
                dTheta = snapValue(dTheta, stepRad);
            }
            Quat qBefore = beforeTransform_.localRotationQuat();
            Quat qAfter = qBefore;
            if (state.space == GizmoSpace::Local) {
                const Vec3 localUnit =
                    (idx == 0) ? Vec3{1, 0, 0} : (idx == 1 ? Vec3{0, 1, 0} : Vec3{0, 0, 1});
                qAfter = safeNormalize(qBefore * quatFromAxisAngle(localUnit, float(dTheta)));
            } else {
                Vec3 axisInParent = dragAxes_[idx];
                if (e.parentId() != 0) {
                    if (Entity p = scene.find(e.parentId())) {
                        Quat pRot = scene.worldTransform(p, false).extractRotation();
                        axisInParent =
                            unit(rotateVec(glm::inverse(pRot), dragAxes_[idx]), dragAxes_[idx]);
                    }
                }
                qAfter = safeNormalize(quatFromAxisAngle(axisInParent, float(dTheta)) * qBefore);
            }
            next.orientation = qAfter;
            next.rotation = quatToEuler(qAfter);
        }
    } else if (state.tool == GizmoTool::Scale) {
        auto clampAxis = [](double v) {
            if (std::abs(v) < 0.01)
                return v < 0.0 ? -0.01f : 0.01f;
            return float(v);
        };
        if (active_ == GizmoHandle::UniformScale) {
            double delta = (localX - dragStartMouseX_) * 0.01;
            if (state.snapEnabled)
                delta = snapValue(delta, double(state.snapScale));
            double factor = std::max(0.05, 1.0 + delta);
            next.scale = {clampAxis(beforeTransform_.scale.x * factor),
                          clampAxis(beforeTransform_.scale.y * factor),
                          clampAxis(beforeTransform_.scale.z * factor)};
        } else {
            int idx = (active_ == GizmoHandle::AxisX) ? 0 : (active_ == GizmoHandle::AxisY ? 1 : 2);
            double curT = dragStartAxisT_, d2 = 0.0;
            if (rayToAxisParam(r, dragOrigin_, dragAxes_[idx], curT, d2)) {
                double s = gizmoScale(dragOrigin_, cam.camera().position);
                double delta = (curT - dragStartAxisT_) / std::max(0.25, s);
                if (state.snapEnabled)
                    delta = snapValue(delta, double(state.snapScale));
                if (state.space == GizmoSpace::Local) {
                    if (idx == 0)
                        next.scale.x = clampAxis(beforeTransform_.scale.x + delta);
                    else if (idx == 1)
                        next.scale.y = clampAxis(beforeTransform_.scale.y + delta);
                    else
                        next.scale.z = clampAxis(beforeTransform_.scale.z + delta);
                } else {
                    WorldTransform wt = scene.worldTransform(e, false);
                    Vec3 localUnit[3] = {
                        unit(wt.col0, {1, 0, 0}),
                        unit(wt.col1, {0, 1, 0}),
                        unit(wt.col2, {0, 0, 1}),
                    };
                    Vec3 wDir = dragAxes_[idx];
                    double wx = dot(wDir, localUnit[0]);
                    double wy = dot(wDir, localUnit[1]);
                    double wz = dot(wDir, localUnit[2]);
                    next.scale.x = clampAxis(beforeTransform_.scale.x + delta * (wx * wx));
                    next.scale.y = clampAxis(beforeTransform_.scale.y + delta * (wy * wy));
                    next.scale.z = clampAxis(beforeTransform_.scale.z + delta * (wz * wz));
                }
            }
        }
    }

    auto &etr = e.transform();
    if (next.position != etr.position || next.rotation != etr.rotation ||
        next.scale != etr.scale || next.orientation != etr.orientation) {
        etr = next;
        etr.hasPrevious = false;
        etr.dirty = true;
        dragChanged_ = true;
    }
}

std::optional<GizmoTransformDelta> GizmoController::endDrag(const Scene &scene) {
    if (active_ == GizmoHandle::None)
        return std::nullopt;
    active_ = GizmoHandle::None;
    if (!dragChanged_)
        return std::nullopt;
    Entity e = scene.find(dragEntityId_);
    if (!e)
        return std::nullopt;
    return GizmoTransformDelta{dragEntityId_, beforeTransform_, e.transform()};
}

void GizmoController::cancelDrag(Scene &scene) {
    if (active_ == GizmoHandle::None)
        return;
    if (Entity e = scene.find(dragEntityId_)) {
        e.transform() = beforeTransform_;
        e.transform().hasPrevious = false;
    }
    active_ = GizmoHandle::None;
    dragChanged_ = false;
}

void GizmoController::emitDebug(DebugDraw &dbg, const Scene &scene, const EditorState &state,
                                const EditorCamera &cam) const {
    if (state.tool == GizmoTool::Select || state.selectedId == 0)
        return;
    Entity e = scene.find(state.selectedId);
    if (!e)
        return;

    WorldTransform wt = scene.worldTransform(e, false);
    Vec3 origin = wt.position;
    Vec3 axes[3];
    computeBasis(wt, state.space, axes);
    double s = gizmoScale(origin, cam.camera().position);
    Vec3 viewDir = unit(cam.camera().position - origin, {0, 0, 1});
    const GizmoHandle hi = active_ != GizmoHandle::None ? active_ : hovered_;
    const GizmoHandle axisHandles[3] = {GizmoHandle::AxisX, GizmoHandle::AxisY, GizmoHandle::AxisZ};

    if (state.tool == GizmoTool::Translate) {
        for (int i = 0; i < 3; ++i) {
            Vec3 col = handleColor(i, hi == axisHandles[i]);
            Vec3 end = origin + axes[i] * float(s * 0.96);
            Vec3 tip = origin + axes[i] * float(s * 1.22);
            dbg.quadRibbon(origin, end, s * 0.022, viewDir, col, 0.95f);
            dbg.cone(end, tip, s * 0.072, 12, col, 0.98f);
        }
        auto drawPlane = [&](GizmoHandle h, int u, int v, Vec3 col) {
            bool lit = (hi == h);
            Vec3 c = lit ? Vec3{1.0f, 0.92f, 0.35f} : col;
            float a = float(s * 0.25), b = float(s * 0.48);
            dbg.solidQuad(origin + axes[u] * a + axes[v] * a, origin + axes[u] * b + axes[v] * a,
                          origin + axes[u] * b + axes[v] * b, origin + axes[u] * a + axes[v] * b, c,
                          lit ? 0.65f : 0.32f);
        };
        drawPlane(GizmoHandle::PlaneXY, 0, 1, {0.26f, 0.56f, 0.96f});
        drawPlane(GizmoHandle::PlaneXZ, 0, 2, {0.24f, 0.84f, 0.36f});
        drawPlane(GizmoHandle::PlaneYZ, 1, 2, {0.92f, 0.24f, 0.24f});
    } else if (state.tool == GizmoTool::Rotate) {
        for (int i = 0; i < 3; ++i) {
            Vec3 col = handleColor(i, hi == axisHandles[i]);
            dbg.ringRibbon(origin, axes[(i + 1) % 3], axes[(i + 2) % 3], s * 0.95, s * 0.022,
                           viewDir, 48, col, 0.92f);
        }
    } else if (state.tool == GizmoTool::Scale) {
        for (int i = 0; i < 3; ++i) {
            Vec3 col = handleColor(i, hi == axisHandles[i]);
            Vec3 end = origin + axes[i] * float(s * 0.95);
            dbg.quadRibbon(origin, end, s * 0.022, viewDir, col, 0.95f);
            dbg.solidCube(end, axes[0], axes[1], axes[2], s * 0.068, col, 0.98f);
        }
        Vec3 centerCol =
            (hi == GizmoHandle::UniformScale) ? Vec3{1.0, 0.92, 0.32} : Vec3{0.92, 0.94, 0.96};
        dbg.solidCube(origin, axes[0], axes[1], axes[2], s * 0.095, centerCol, 0.95f);
    }
}

} // namespace sos::editor
