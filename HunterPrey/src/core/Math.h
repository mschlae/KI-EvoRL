#pragma once
// Kleine 2D-Mathebibliothek (bewusst ohne Abhaengigkeiten).
#include <algorithm>
#include <cmath>

namespace hp {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2() = default;
    constexpr Vec2(float x_, float y_) : x(x_), y(y_) {}

    constexpr Vec2 operator+(Vec2 o) const { return {x + o.x, y + o.y}; }
    constexpr Vec2 operator-(Vec2 o) const { return {x - o.x, y - o.y}; }
    constexpr Vec2 operator*(float s) const { return {x * s, y * s}; }
    constexpr Vec2 operator/(float s) const { return {x / s, y / s}; }
    constexpr Vec2 operator-() const { return {-x, -y}; }
    Vec2& operator+=(Vec2 o) { x += o.x; y += o.y; return *this; }
    Vec2& operator-=(Vec2 o) { x -= o.x; y -= o.y; return *this; }
    Vec2& operator*=(float s) { x *= s; y *= s; return *this; }

    constexpr float dot(Vec2 o) const { return x * o.x + y * o.y; }
    constexpr float cross(Vec2 o) const { return x * o.y - y * o.x; }
    constexpr float lengthSq() const { return x * x + y * y; }
    float length() const { return std::sqrt(lengthSq()); }
    float angle() const { return std::atan2(y, x); }
    Vec2 normalized() const {
        const float l = length();
        return l > 1e-6f ? Vec2{x / l, y / l} : Vec2{1.0f, 0.0f};
    }
    static Vec2 fromAngle(float a) { return {std::cos(a), std::sin(a)}; }
};

constexpr Vec2 operator*(float s, Vec2 v) { return v * s; }

inline float distance(Vec2 a, Vec2 b) { return (a - b).length(); }
inline float distanceSq(Vec2 a, Vec2 b) { return (a - b).lengthSq(); }

// Winkel auf [-pi, pi] normieren.
inline float wrapAngle(float a) {
    a = std::fmod(a + kPi, kTwoPi);
    if (a < 0.0f) a += kTwoPi;
    return a - kPi;
}

inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

} // namespace hp
