// Minimal 3D matematika: Vec3, kvaternion, Mat4 (column-major). Tashqi kutubxona yo'q.
#pragma once

#include <cmath>

namespace m3d {

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct Vec3 { float x, y, z; };

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return Vec3{a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return Vec3{a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, float s) { return Vec3{a.x * s, a.y * s, a.z * s}; }
inline Vec3& operator+=(Vec3& a, const Vec3& b) { a.x += b.x; a.y += b.y; a.z += b.z; return a; }
inline Vec3& operator-=(Vec3& a, const Vec3& b) { a.x -= b.x; a.y -= b.y; a.z -= b.z; return a; }

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(const Vec3& a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalize(const Vec3& a) {
    float l = length(a);
    return l > 1e-6f ? a * (1.0f / l) : Vec3{0.0f, 0.0f, 0.0f};
}

struct Quat { float x, y, z, w; };

inline Quat qmul(const Quat& a, const Quat& b) {
    return Quat{
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}
inline Quat qnormalize(const Quat& q) {
    float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (l < 1e-6f) return Quat{0.0f, 0.0f, 0.0f, 1.0f};
    float i = 1.0f / l;
    return Quat{q.x * i, q.y * i, q.z * i, q.w * i};
}
inline Quat qconj(const Quat& q) { return Quat{-q.x, -q.y, -q.z, q.w}; }

inline Vec3 qrot(const Quat& q, const Vec3& v) {
    Vec3 u{q.x, q.y, q.z};
    Vec3 t = cross(u, v) + v * q.w;
    return v + cross(u, t) * 2.0f;
}
inline Quat qaxis(const Vec3& axis, float angle) {
    Vec3 a = normalize(axis);
    float h = angle * 0.5f;
    float s = std::sin(h);
    return Quat{a.x * s, a.y * s, a.z * s, std::cos(h)};
}
// Burchak tezligi (rad/s) bilan integratsiya.
inline Quat qintegrate(const Quat& q, const Vec3& w, float dt) {
    Quat dq{w.x * dt * 0.5f, w.y * dt * 0.5f, w.z * dt * 0.5f, 0.0f};
    Quat r = qmul(dq, q);
    return qnormalize(Quat{q.x + r.x, q.y + r.y, q.z + r.z, q.w + r.w});
}

struct Mat4 { float m[16]; };

inline Mat4 mat4zero() { return Mat4{}; }

inline Mat4 mat4mul(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int c = 0; c < 4; ++c) {
        for (int i = 0; i < 4; ++i) {
            float s = 0.0f;
            for (int k = 0; k < 4; ++k) s += a.m[k * 4 + i] * b.m[c * 4 + k];
            r.m[c * 4 + i] = s;
        }
    }
    return r;
}

inline Mat4 perspective(float fovYRad, float aspect, float nearZ, float farZ) {
    float t = 1.0f / std::tan(fovYRad * 0.5f);
    Mat4 r{};
    r.m[0] = t / aspect;
    r.m[5] = t;
    r.m[10] = (farZ + nearZ) / (nearZ - farZ);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * farZ * nearZ) / (nearZ - farZ);
    return r;
}

inline Mat4 lookAt(const Vec3& eye, const Vec3& center, const Vec3& upHint) {
    Vec3 f = normalize(center - eye);
    Vec3 s = normalize(cross(f, upHint));
    Vec3 u = cross(s, f);
    Mat4 r{};
    r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;  r.m[12] = -dot(s, eye);
    r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;  r.m[13] = -dot(u, eye);
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] = dot(f, eye);
    r.m[15] = 1.0f;
    return r;
}

}  // namespace m3d
