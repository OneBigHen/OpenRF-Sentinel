#pragma once

#include <cstdint>
#include <cstdlib>
#include <cmath>

inline float fabsf(float value) { return std::fabs(value); }

template <typename T>
constexpr T min(T left, T right) { return left < right ? left : right; }

template <typename T>
constexpr T max(T left, T right) { return left > right ? left : right; }

template <typename T>
constexpr T constrain(T value, T low, T high) {
  return value < low ? low : (value > high ? high : value);
}
