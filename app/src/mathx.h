// Small maths library: vectors, quaternions and 4x4 matrices.
// Conventions: Y is up, the character faces +Z, its left side is +X. Angles are in degrees at
// the API surface and radians inside. Quaternions are (x, y, z, w). Matrices are column-major.
#pragma once
#include <algorithm>
#include <cmath>

namespace px {

constexpr float PI = 3.14159265358979f;
inline float rad(float d) { return d * PI / 180.f; }
inline float deg(float r) { return r * 180.f / PI; }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float smooth(float t) { t = clampf(t, 0, 1); return t * t * (3 - 2 * t); }

struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3() = default;
    Vec3(float X, float Y, float Z) : x(X), y(Y), z(Z) {}
    float& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
    float operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(float s, Vec3 a) { return a * s; }
inline Vec3 operator*(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline Vec3 operator/(Vec3 a, float s) { return {a.x / s, a.y / s, a.z / s}; }
inline Vec3& operator+=(Vec3& a, Vec3 b) { a = a + b; return a; }
inline Vec3& operator-=(Vec3& a, Vec3 b) { a = a - b; return a; }
inline Vec3& operator*=(Vec3& a, float s) { a = a * s; return a; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalize(Vec3 a) { float l = length(a); return l > 1e-12f ? a / l : Vec3(0, 1, 0); }
inline Vec3 lerp(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }
inline Vec3 vmin(Vec3 a, Vec3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
inline Vec3 vmax(Vec3 a, Vec3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
    Quat() = default;
    Quat(float X, float Y, float Z, float W) : x(X), y(Y), z(Z), w(W) {}
};
inline Quat operator*(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat conj(Quat q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat qnormalize(Quat q) {
    float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return l > 1e-12f ? Quat{q.x / l, q.y / l, q.z / l, q.w / l} : Quat{};
}
inline Vec3 rotate(Quat q, Vec3 v) {
    Vec3 u{q.x, q.y, q.z};
    return v + 2.f * cross(u, cross(u, v) + v * q.w);
}
inline Quat axisAngle(Vec3 axis, float radians) {
    axis = normalize(axis);
    float s = std::sin(radians * .5f);
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(radians * .5f)};
}
inline Quat rotX(float d) { return axisAngle({1, 0, 0}, rad(d)); }
inline Quat rotY(float d) { return axisAngle({0, 1, 0}, rad(d)); }
inline Quat rotZ(float d) { return axisAngle({0, 0, 1}, rad(d)); }
// Shortest rotation that takes direction a to direction b.
inline Quat arc(Vec3 a, Vec3 b) {
    a = normalize(a); b = normalize(b);
    float c = dot(a, b);
    if (c > 0.99999f) return {};
    if (c < -0.99999f) {
        Vec3 p = cross(a, std::fabs(a.x) < 0.9f ? Vec3(1, 0, 0) : Vec3(0, 0, 1));
        return axisAngle(p, PI);
    }
    Vec3 v = cross(a, b);
    return qnormalize({v.x, v.y, v.z, 1 + c});
}
inline Quat slerp(Quat a, Quat b, float t) {
    float c = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (c < 0) { b = {-b.x, -b.y, -b.z, -b.w}; c = -c; }
    if (c > 0.9995f) return qnormalize({lerpf(a.x, b.x, t), lerpf(a.y, b.y, t), lerpf(a.z, b.z, t), lerpf(a.w, b.w, t)});
    float th = std::acos(c), s = std::sin(th);
    float wa = std::sin((1 - t) * th) / s, wb = std::sin(t * th) / s;
    return {a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb};
}

// Local transform of one bone: translation, rotation, scale.
struct TRS {
    Vec3 t;
    Quat r;
    Vec3 s{1, 1, 1};
};
inline TRS blend(const TRS& a, const TRS& b, float w) { return {lerp(a.t, b.t, w), slerp(a.r, b.r, w), lerp(a.s, b.s, w)}; }

struct Mat4 {
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float& at(int row, int col) { return m[col * 4 + row]; }
    float at(int row, int col) const { return m[col * 4 + row]; }
};
inline Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int c = 0; c < 4; ++c)
        for (int rw = 0; rw < 4; ++rw) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.at(rw, k) * b.at(k, c);
            r.at(rw, c) = s;
        }
    return r;
}
inline Vec3 transformPoint(const Mat4& a, Vec3 p) {
    return {a.at(0, 0) * p.x + a.at(0, 1) * p.y + a.at(0, 2) * p.z + a.at(0, 3),
            a.at(1, 0) * p.x + a.at(1, 1) * p.y + a.at(1, 2) * p.z + a.at(1, 3),
            a.at(2, 0) * p.x + a.at(2, 1) * p.y + a.at(2, 2) * p.z + a.at(2, 3)};
}
inline Mat4 compose(const TRS& x) {
    Mat4 r;
    Vec3 cx = rotate(x.r, {x.s.x, 0, 0}), cy = rotate(x.r, {0, x.s.y, 0}), cz = rotate(x.r, {0, 0, x.s.z});
    r.at(0, 0) = cx.x; r.at(1, 0) = cx.y; r.at(2, 0) = cx.z;
    r.at(0, 1) = cy.x; r.at(1, 1) = cy.y; r.at(2, 1) = cy.z;
    r.at(0, 2) = cz.x; r.at(1, 2) = cz.y; r.at(2, 2) = cz.z;
    r.at(0, 3) = x.t.x; r.at(1, 3) = x.t.y; r.at(2, 3) = x.t.z;
    return r;
}
inline Mat4 translation(Vec3 t) { Mat4 r; r.at(0, 3) = t.x; r.at(1, 3) = t.y; r.at(2, 3) = t.z; return r; }
inline Mat4 perspective(float fovyDeg, float aspect, float zn, float zf) {
    Mat4 r; float f = 1.f / std::tan(rad(fovyDeg) * .5f);
    for (float& v : r.m) v = 0;
    r.at(0, 0) = f / aspect; r.at(1, 1) = f; r.at(2, 2) = (zf + zn) / (zn - zf); r.at(2, 3) = 2 * zf * zn / (zn - zf); r.at(3, 2) = -1;
    return r;
}
inline Mat4 ortho(float l, float r_, float b, float t, float n, float f) {
    Mat4 r;
    r.at(0, 0) = 2 / (r_ - l); r.at(1, 1) = 2 / (t - b); r.at(2, 2) = -2 / (f - n);
    r.at(0, 3) = -(r_ + l) / (r_ - l); r.at(1, 3) = -(t + b) / (t - b); r.at(2, 3) = -(f + n) / (f - n);
    return r;
}
inline Mat4 lookAt(Vec3 eye, Vec3 at, Vec3 up) {
    Vec3 f = normalize(at - eye), s = normalize(cross(f, up)), u = cross(s, f);
    Mat4 r;
    r.at(0, 0) = s.x; r.at(0, 1) = s.y; r.at(0, 2) = s.z; r.at(0, 3) = -dot(s, eye);
    r.at(1, 0) = u.x; r.at(1, 1) = u.y; r.at(1, 2) = u.z; r.at(1, 3) = -dot(u, eye);
    r.at(2, 0) = -f.x; r.at(2, 1) = -f.y; r.at(2, 2) = -f.z; r.at(2, 3) = dot(f, eye);
    return r;
}
// Inverse of a rigid transform with uniform or non-uniform scale (general affine inverse).
inline Mat4 affineInverse(const Mat4& a) {
    float m00 = a.at(0, 0), m01 = a.at(0, 1), m02 = a.at(0, 2);
    float m10 = a.at(1, 0), m11 = a.at(1, 1), m12 = a.at(1, 2);
    float m20 = a.at(2, 0), m21 = a.at(2, 1), m22 = a.at(2, 2);
    float det = m00 * (m11 * m22 - m12 * m21) - m01 * (m10 * m22 - m12 * m20) + m02 * (m10 * m21 - m11 * m20);
    float id = std::fabs(det) > 1e-20f ? 1.f / det : 0.f;
    Mat4 r;
    r.at(0, 0) = (m11 * m22 - m12 * m21) * id; r.at(0, 1) = (m02 * m21 - m01 * m22) * id; r.at(0, 2) = (m01 * m12 - m02 * m11) * id;
    r.at(1, 0) = (m12 * m20 - m10 * m22) * id; r.at(1, 1) = (m00 * m22 - m02 * m20) * id; r.at(1, 2) = (m02 * m10 - m00 * m12) * id;
    r.at(2, 0) = (m10 * m21 - m11 * m20) * id; r.at(2, 1) = (m01 * m20 - m00 * m21) * id; r.at(2, 2) = (m00 * m11 - m01 * m10) * id;
    Vec3 t{a.at(0, 3), a.at(1, 3), a.at(2, 3)};
    r.at(0, 3) = -(r.at(0, 0) * t.x + r.at(0, 1) * t.y + r.at(0, 2) * t.z);
    r.at(1, 3) = -(r.at(1, 0) * t.x + r.at(1, 1) * t.y + r.at(1, 2) * t.z);
    r.at(2, 3) = -(r.at(2, 0) * t.x + r.at(2, 1) * t.y + r.at(2, 2) * t.z);
    return r;
}

}  // namespace px
