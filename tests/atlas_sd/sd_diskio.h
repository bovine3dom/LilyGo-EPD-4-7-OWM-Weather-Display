// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "SPI.h"
using BYTE=uint8_t;
using UINT=unsigned;
using DWORD=uint32_t;
using WORD=uint16_t;
using DSTATUS=int;
using DRESULT=int;
constexpr int RES_OK=0,RES_ERROR=1,RES_WRPRT=2,RES_PARERR=3,CTRL_SYNC=1,GET_SECTOR_COUNT=2,GET_SECTOR_SIZE=3,GET_BLOCK_SIZE=4;
constexpr int STA_PROTECT=4,STA_NOINIT=1,STA_NODISK=2;
inline bool absent=false;
inline unsigned mounts=0,opens=0;
inline BYTE sdcard_init(int,MockSPI*,int){assert(SPI.active);++mounts;return absent?0xff:0;}
inline void sdcard_uninit(BYTE){assert(opens==0);}
inline uint32_t sdcard_num_sectors(BYTE){return 8000000;}
inline unsigned sdcard_type(BYTE){return 3;}
inline int disk_initialize(BYTE){return 0;}
inline DRESULT disk_read(BYTE,BYTE* out,uint32_t at,unsigned n){
    assert(n==1 && at==0);
    memset(out,0,512);out[0]=0xeb;out[12]=2;out[13]=64;out[14]=32;out[16]=2;
    out[34]=100;out[37]=10;out[510]=85;out[511]=170;return RES_OK;
}
