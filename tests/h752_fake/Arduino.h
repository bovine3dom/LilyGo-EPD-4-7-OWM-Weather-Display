// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <cstdlib>
inline void* ps_malloc(size_t n){return std::malloc(n);}
inline void* ps_realloc(void* p,size_t n){return std::realloc(p,n);}
inline void* ps_calloc(size_t n,size_t size){return std::calloc(n,size);}
inline uint32_t fakeMs=0,fakeMsStep=0;
inline unsigned long millis(){return fakeMs+=fakeMsStep;}
struct TestSerial { void printf(const char*, ...) {} void println(const char*) {} };
inline TestSerial Serial;
