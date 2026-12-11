// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace field {
// With no route/time prior, a constant-velocity forecast accumulates acceleration noise.
// Var(v) = 1 + 0.5*t in (m/s)^2. Hold the last publishable position once sigma(v) exceeds 6 m/s.
constexpr float UnassistedSeconds=(6.f*6.f-1.f)/.5f;
}
