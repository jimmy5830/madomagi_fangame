#pragma once

// Minimal, allocation-free 3D math shared by Client (prediction, visuals) and
// Server (authoritative simulation, hit validation). Types are trivially copyable,
// 4-byte aligned, and safe to embed directly in #pragma pack(1) packets.

#include <cmath>

namespace math
{

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kEpsilon = 1e-6f;

struct Vec3
{
    float x;
    float y;
    float z;

    constexpr Vec3 operator+(const Vec3& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator-() const noexcept { return {-x, -y, -z}; }
    constexpr Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }
    constexpr Vec3& operator+=(const Vec3& o) noexcept
    {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }
};

[[nodiscard]] constexpr Vec3 operator*(float s, const Vec3& v) noexcept { return v * s; }
[[nodiscard]] constexpr float Dot(const Vec3& a, const Vec3& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
[[nodiscard]] constexpr Vec3 Cross(const Vec3& a, const Vec3& b) noexcept
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
[[nodiscard]] constexpr float LengthSq(const Vec3& v) noexcept { return Dot(v, v); }
[[nodiscard]] inline float Length(const Vec3& v) noexcept { return std::sqrt(LengthSq(v)); }
[[nodiscard]] inline Vec3 Normalize(const Vec3& v) noexcept
{
    const float len = Length(v);
    return len > kEpsilon ? v * (1.0f / len) : Vec3{0.0f, 0.0f, 0.0f};
}
[[nodiscard]] constexpr float Clamp(float v, float lo, float hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }

// Unit quaternion (x, y, z, w).
struct Quat
{
    float x;
    float y;
    float z;
    float w;

    [[nodiscard]] static constexpr Quat Identity() noexcept { return {0.0f, 0.0f, 0.0f, 1.0f}; }

    // Rotation about +Y (up). Yaw 0 faces +Z.
    [[nodiscard]] static Quat FromYaw(float yawRadians) noexcept
    {
        const float h = yawRadians * 0.5f;
        return {0.0f, std::sin(h), 0.0f, std::cos(h)};
    }
};

// v' = v + 2w(q x v) + 2(q x (q x v))
[[nodiscard]] constexpr Vec3 Rotate(const Quat& q, const Vec3& v) noexcept
{
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = 2.0f * Cross(u, v);
    return v + q.w * t + Cross(u, t);
}

} // namespace math
