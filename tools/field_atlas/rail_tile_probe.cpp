// SPDX-License-Identifier: GPL-3.0-only
// Exercise the ESP32-S3 map reader with host file pages. Coordinates are WGS84 E5 integers.
#include "rail_tiles.hpp"
#include <fstream>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
namespace tiles=field::tiles;
int main(int argc,char** argv){
    try{
        if(argc!=9&&argc!=10)throw std::runtime_error("rail_tile_probe FILE ORIGIN_SHA W S E N detail|overview0..3|auto LIMIT [--dump]");
        std::string hash=argv[2],mode=argv[7];bool dump=argc==10&&std::string(argv[9])=="--dump";
        if(hash.size()!=64||(argc==10&&!dump))throw std::runtime_error("Invalid source key or output mode");
        auto nib=[](char c){if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;throw std::runtime_error("Use lowercase hex");};
        uint8_t expected[32];for(int i=0;i<32;++i)expected[i]=uint8_t(nib(hash[2*i])*16+nib(hash[2*i+1]));
        tiles::Box view{std::stoi(argv[3]),std::stoi(argv[4]),std::stoi(argv[5]),std::stoi(argv[6])};unsigned limit=std::stoul(argv[8]);
        std::ifstream file(argv[1],std::ios::binary);if(!file)throw std::runtime_error("Cannot open map");
        auto rd=[&](uint32_t pg,uint8_t* dst){return bool(file.seekg(uint64_t(pg)*4096).read(reinterpret_cast<char*>(dst),4096));};
        tiles::RailTiles map;tiles::Result r=tiles::Result::Invalid;unsigned emitted=0;int level=-1;
        std::cout<<"{\"rows\":[";
        auto line=[&](const tiles::Edge& e){
            if(dump){if(emitted)std::cout<<',';std::cout<<'['<<e.a.id<<','<<e.b.id<<','<<e.a.x<<','<<e.a.y<<','<<e.b.x<<','<<e.b.y<<','<<unsigned(e.flags)<<']';}++emitted;};
        auto mask=[&](tiles::Box b,const uint8_t* data){
            if(dump){
                if(emitted)std::cout<<',';
                std::cout<<'['<<b.w<<','<<b.s<<','<<b.e-b.w<<",\"";const char* hx="0123456789abcdef";
                for(int i=0;i<128;++i){std::cout<<hx[data[i]>>4]<<hx[data[i]&15];}
                std::cout<<"\"]";
            }++emitted;};
        if(map.open(rd,std::filesystem::file_size(argv[1]),expected)){
            if(mode=="detail")r=map.detail(rd,view,limit,line);
            else if(mode=="auto")r=map.viewport(rd,view,540,960,limit,512,level,line,mask);
            else if(mode.size()==9&&mode.substr(0,8)=="overview"&&mode[8]>='0'&&mode[8]<='3'){
                level=mode[8]-'0';r=map.overview(rd,view,unsigned(level),limit,mask);
            }else throw std::runtime_error("Unknown map level");
        }
        const char* names[]={"ok","outside","too wide","invalid"};
        std::cout<<"],\"status\":\""<<names[unsigned(r)]<<"\",\"emitted\":"<<emitted<<",\"examined\":"<<map.examined
                 <<",\"level\":"<<level<<",\"cold_pages\":"<<map.reads<<",\"clipped\":"<<(map.clipped?"true":"false")<<",\"reader_bytes\":"<<sizeof map<<"}\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}return 0;
}
