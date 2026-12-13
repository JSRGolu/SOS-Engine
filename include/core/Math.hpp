#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace sos {
struct Vec3 {
    double x{}, y{}, z{};
    Vec3 operator+(Vec3 b) const { return {x + b.x, y + b.y, z + b.z}; }
    Vec3 operator-(Vec3 b) const { return {x - b.x, y - b.y, z - b.z}; }
    Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    Vec3 &operator+=(Vec3 b) { return *this = *this + b; }
    bool operator==(const Vec3 &) const = default;
};
inline double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline Vec3 unit(Vec3 v, Vec3 fallback = {0, 1, 0}) {
    double n = length(v);
    return n > 1e-10 ? v * (1 / n) : fallback;
}
inline double smooth(double lo, double hi, double v) {
    double t = std::clamp((v - lo) / (hi - lo), 0., 1.);
    return t * t * (3 - 2 * t);
}
constexpr double pi = std::numbers::pi_v<double>;
struct Box {
    Vec3 center, half;
    bool operator==(const Box &) const = default;
};

/// Unit quaternion (x, y, z, w) for gimbal-lock-free rotations and SLERP animation blending.
struct Quat {
    double x = 0, y = 0, z = 0, w = 1;
    bool operator==(const Quat &) const = default;

    static Quat identity() { return {0, 0, 0, 1}; }
    static Quat normalize(Quat q) {
        double n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        return n > 1e-12 ? Quat{q.x / n, q.y / n, q.z / n, q.w / n} : identity();
    }
    static Quat fromAxisAngle(Vec3 axis, double radians) {
        Vec3 a = unit(axis, {0, 1, 0});
        double half = radians * .5, s = std::sin(half);
        return normalize({a.x * s, a.y * s, a.z * s, std::cos(half)});
    }
    /// Matches TransformComponent's Euler convention (yaw about -Y heading, pitch about X, roll Z).
    static Quat fromBasis(Vec3 col0, Vec3 col1, Vec3 col2) {
        // Shepperd's method on orthonormal 3x3 rotation matrix [col0 col1 col2].
        double tr = col0.x + col1.y + col2.z;
        Quat q;
        if (tr > 0.) {
            double s = std::sqrt(tr + 1.) * 2.;
            q = {(col1.z - col2.y) / s, (col2.x - col0.z) / s, (col0.y - col1.x) / s, .25 * s};
        } else if (col0.x > col1.y && col0.x > col2.z) {
            double s = std::sqrt(1. + col0.x - col1.y - col2.z) * 2.;
            q = {.25 * s, (col1.x + col0.y) / s, (col2.x + col0.z) / s, (col1.z - col2.y) / s};
        } else if (col1.y > col2.z) {
            double s = std::sqrt(1. + col1.y - col0.x - col2.z) * 2.;
            q = {(col1.x + col0.y) / s, .25 * s, (col2.y + col1.z) / s, (col2.x - col0.z) / s};
        } else {
            double s = std::sqrt(1. + col2.z - col0.x - col1.y) * 2.;
            q = {(col2.x + col0.z) / s, (col2.y + col1.z) / s, .25 * s, (col0.y - col1.x) / s};
        }
        return normalize(q);
    }
    Quat operator*(Quat b) const {
        return {w * b.x + x * b.w + y * b.z - z * b.y,
                w * b.y - x * b.z + y * b.w + z * b.x,
                w * b.z + x * b.y - y * b.x + z * b.w,
                w * b.w - x * b.x - y * b.y - z * b.z};
    }
    Vec3 rotate(Vec3 v) const {
        Vec3 u{x, y, z};
        Vec3 t = cross(u, v) * 2.;
        return v + t * w + cross(u, t);
    }
    void toBasis(Vec3 &col0, Vec3 &col1, Vec3 &col2) const {
        double xx = x * x, yy = y * y, zz = z * z;
        double xy = x * y, xz = x * z, yz = y * z;
        double wx = w * x, wy = w * y, wz = w * z;
        col0 = {1. - 2. * (yy + zz), 2. * (xy + wz), 2. * (xz - wy)};
        col1 = {2. * (xy - wz), 1. - 2. * (xx + zz), 2. * (yz + wx)};
        col2 = {2. * (xz + wy), 2. * (yz - wx), 1. - 2. * (xx + yy)};
    }
    static Quat slerp(Quat a, Quat b, double t) {
        a = normalize(a);
        b = normalize(b);
        double d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
        if (d < 0.) {
            d = -d;
            b = {-b.x, -b.y, -b.z, -b.w};
        }
        if (d > .9995)
            return normalize({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
                              a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t});
        double theta = std::acos(std::clamp(d, -1., 1.));
        double sinT = std::sin(theta);
        double w0 = std::sin((1. - t) * theta) / sinT;
        double w1 = std::sin(t * theta) / sinT;
        return normalize(
            {a.x * w0 + b.x * w1, a.y * w0 + b.y * w1, a.z * w0 + b.z * w1, a.w * w0 + b.w * w1});
    }
};

/// Column-major 4x4 matrix (m[col*4 + row]) matching OpenGL and glTF conventions.
struct Mat4 {
    std::array<double, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static Mat4 identity() { return {}; }
    static Mat4 fromColumns(Vec3 c0, Vec3 c1, Vec3 c2, Vec3 pos) {
        Mat4 r;
        r.m = {c0.x, c0.y, c0.z, 0, c1.x, c1.y, c1.z, 0,
               c2.x, c2.y, c2.z, 0, pos.x, pos.y, pos.z, 1};
        return r;
    }
    Mat4 operator*(const Mat4 &b) const {
        Mat4 out;
        out.m.fill(0);
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r)
                for (int k = 0; k < 4; ++k)
                    out.m[c * 4 + r] += m[k * 4 + r] * b.m[c * 4 + k];
        return out;
    }
    Vec3 transformPoint(Vec3 p) const {
        return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12],
                m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
    }
    Vec3 transformVector(Vec3 v) const {
        return {m[0] * v.x + m[4] * v.y + m[8] * v.z,
                m[1] * v.x + m[5] * v.y + m[9] * v.z,
                m[2] * v.x + m[6] * v.y + m[10] * v.z};
    }
    /// Exact inverse for any invertible affine transform [M t; 0 1].
    Mat4 inverseAffine() const {
        Vec3 c0{m[0], m[1], m[2]}, c1{m[4], m[5], m[6]}, c2{m[8], m[9], m[10]},
            t{m[12], m[13], m[14]};
        Vec3 r0 = cross(c1, c2), r1 = cross(c2, c0), r2 = cross(c0, c1);
        double det = dot(c0, r0);
        if (std::abs(det) < 1e-12)
            return identity();
        double inv = 1. / det;
        r0 = r0 * inv;
        r1 = r1 * inv;
        r2 = r2 * inv;
        Vec3 ic0{r0.x, r1.x, r2.x}, ic1{r0.y, r1.y, r2.y}, ic2{r0.z, r1.z, r2.z};
        Vec3 it{-(ic0.x * t.x + ic1.x * t.y + ic2.x * t.z),
                -(ic0.y * t.x + ic1.y * t.y + ic2.y * t.z),
                -(ic0.z * t.x + ic1.z * t.y + ic2.z * t.z)};
        return fromColumns(ic0, ic1, ic2, it);
    }
    void toFloat(float dst[16]) const {
        for (int i = 0; i < 16; ++i)
            dst[i] = float(m[i]);
    }
};
} // namespace sos
