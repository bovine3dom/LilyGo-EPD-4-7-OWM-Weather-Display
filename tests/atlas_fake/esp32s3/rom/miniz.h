// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <zlib.h>
constexpr int TINFL_FLAG_PARSE_ZLIB_HEADER=1;
inline size_t tinfl_decompress_mem_to_mem(void* dst,size_t cap,const void* src,size_t len,int){
    uLongf n=cap;return uncompress(static_cast<Bytef*>(dst),&n,static_cast<const Bytef*>(src),len)==Z_OK?n:size_t(-1);
}
