// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <openssl/sha.h>
inline int mbedtls_sha256_ret(const uint8_t* src,size_t len,uint8_t* out,int){return SHA256(src,len,out)?0:1;}
