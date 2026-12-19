// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Dimension changes affect the in-memory layout of the whole estimator.
// Reference binaries only read observations. Keep the SD formats fixed.
namespace rail_limits {
#ifdef H752_REFERENCE
#if defined(ARDUINO_ARCH_ESP32) || defined(ARDUINO)
#error Reference limits require a separate host executable
#endif
constexpr unsigned variant=H752_REFERENCE;
static_assert(variant<16);
#else
constexpr unsigned variant=0;
#endif
constexpr unsigned services=variant&1?12:6;
constexpr unsigned graph=variant&2?12:6;
constexpr unsigned divisions=variant&4?2:1;
constexpr unsigned history=variant&8?4:1;
}
