// SPDX-License-Identifier: GPL-3.0-only
// Adapter for the Python image test. Input: Spleen FONT section and a full native plane.
#include "../firmware/atlas_pro/src/portrait_ink.h"
#include "../firmware/common/battery_eta.h"
#include <array>
#include <cstdlib>
#include <iostream>

int main(int argc,char** argv){
    if(argc!=9)return 2;
    std::array<uint8_t,95*16> font{};
    std::array<uint8_t,field::Plane> frame{};
    if(!std::cin.read(reinterpret_cast<char*>(font.data()),font.size()) ||
       !std::cin.read(reinterpret_cast<char*>(frame.data()),frame.size()))return 1;
    char line[37];
    h752::footer(line,std::atoi(argv[1]),std::atoi(argv[2]),
        {static_cast<h752::Flow>(std::atoi(argv[3])),std::atoi(argv[4]),std::atoi(argv[5])!=0},std::atoi(argv[6])!=0);
    badge::portraitFlag(frame.data(),font.data(),argv[7]);
    badge::portraitStatus(frame.data(),font.data(),line);badge::portraitClock(frame.data(),font.data(),argv[8]);
    return std::cout.write(reinterpret_cast<char*>(frame.data()),frame.size())?0:1;
}
