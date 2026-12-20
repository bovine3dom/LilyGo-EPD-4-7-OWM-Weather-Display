// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_volume.h"
#include <cstring>

namespace badge::card {
// TinyUSB may split one SCSI command across many callbacks. Offset is
// relative to the command LBA. Validate the entire chunk before any I/O.
struct UsbSectors {
    uint32_t sectors=0;
    RideVolume volume{};
    bool writable=false;
    static constexpr unsigned Block=512;
    alignas(4) uint8_t scratch[Block];

    template<class Disk> bool transfer(Disk& disk,bool write,uint32_t lba,uint32_t offset,void* data,uint32_t size){
        uint64_t pos=uint64_t(lba)*Block+offset,end=pos+size;
        if(!data || !size || end>uint64_t(sectors)*Block)return false;
        // Show the actual partition table. Limit writes to the validated FAT32 volume.
        if(write && (!writable || pos<uint64_t(volume.start)*Block ||
                     end>(uint64_t(volume.start)+volume.count)*Block))return false;
        auto p=static_cast<uint8_t*>(data);
        while(size){
            uint32_t at=pos/Block,skip=pos%Block,n;
            if(skip || size<Block){
                n=size<Block-skip?size:Block-skip;
                if(!disk.read(at,scratch,1))return false;
                if(write){
                    std::memcpy(scratch+skip,p,n);
                    if(!disk.write(at,scratch,1))return false;
                }else std::memcpy(p,scratch+skip,n);
            }else{
                uint32_t count=size/Block;n=count*Block;
                if(!(write?disk.write(at,p,count):disk.read(at,p,count)))return false;
            }
            pos+=n;p+=n;size-=n;
        }
        return !write || disk.sync();
    }
};
}
