// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/field_atlas/tracker.hpp"

namespace badge::card {
// The graph, atlas and timed paths use the same chart. Subtract the
// integer origin before conversion to float to retain metre precision.
struct RailChart {
    static constexpr float dx=1.11320f*.680720869f,dy=1.11132f;
    static field::V point(int x,int y){return {(x-900000)*dx,(y-4710000)*dy};}
    static double latitude(field::V p){return 47.1+p.y/(100000.*dy);}
    static double longitude(field::V p){return 9.+p.x/(100000.*dx);}
    static field::V fine(int x,int y){return {(x-9000000)*(.1f*dx),(y-47100000)*(.1f*dy)};}
};
}
