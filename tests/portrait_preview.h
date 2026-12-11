// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cassert>
#include <cstdint>
#include <fstream>
#include <string>
namespace preview {
inline void save(const uint8_t* fb,const std::string& folder,const std::string& name){
    if(folder.empty())return;
    std::ofstream out(folder+"/"+name+".pbm",std::ios::binary);out<<"P4\n540 960\n";
    for(int y=0;y<960;++y)for(int x=0;x<540;x+=8){unsigned byte=0;
        for(int i=0;i<8 && x+i<540;++i)if(fb[(539-x-i)*120+y/8]&(128>>(y%8)))byte|=128>>i;
        out.put(char(byte));}assert(out.good());
}
}
