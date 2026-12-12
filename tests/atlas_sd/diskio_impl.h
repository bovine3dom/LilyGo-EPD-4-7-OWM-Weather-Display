// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "sd_diskio.h"
constexpr int ESP_OK=0,FF_VOLUMES=3;
struct ff_diskio_impl_t {
    DSTATUS (*init)(BYTE);
    DSTATUS (*status)(BYTE);
    DRESULT (*read)(BYTE,BYTE*,DWORD,UINT);
    DRESULT (*write)(BYTE,const BYTE*,DWORD,UINT);
    DRESULT (*ioctl)(BYTE,BYTE,void*);
};
inline void ff_diskio_register(BYTE,const ff_diskio_impl_t*){}
inline void ff_diskio_unregister(BYTE){}
inline int ff_diskio_get_drive(BYTE* p){*p=1;return 0;}
