// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
// Checked, little-endian host tables from route_fill.unpack.
namespace ridebook::bake {
#pragma pack(push,1)
struct Platform {int32_t y,x;uint32_t site;};
struct Run {uint32_t vehicle,service,first;uint16_t at,n,mask,pad;};
struct Call {uint32_t site,arr,dep,word,flags;};
struct Section {uint32_t vehicle,service;uint16_t at,n;uint32_t pattern;};
struct Pattern {uint32_t shape,base,n;};
struct Mark {uint32_t cm,flags;};
struct Shape {uint32_t first,n,length;};
struct Vertex {int32_t y,x;uint32_t cm;};
struct Range {uint32_t first,n;};
struct Limit {uint32_t end;uint16_t kmh;uint8_t cover,reserved;};
#pragma pack(pop)
static_assert(sizeof(Run)==20 && sizeof(Call)==20 && sizeof(Section)==16);
}
