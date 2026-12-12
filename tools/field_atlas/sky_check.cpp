// SPDX-License-Identifier: GPL-3.0-only
// Replay the embedded reader on a local file. Optionally read named longitude/latitude pairs from stdin.
#include "sky_tiles.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <zlib.h>
using namespace field::sky;
uint32_t checksum(const uint8_t* p,size_t n){return crc32(0,p,n);}
int main(int argc,char** argv){
    try{
        bool points=argc==3 && std::string(argv[2])=="--points";
        bool exact=argc==3 && std::string(argv[2])=="--exact";
        if(argc!=2 && !points && !exact)throw std::runtime_error("sky_check SKY1 [--points | --exact]");
        auto bytes=std::filesystem::file_size(argv[1]);
        if(bytes>UINT32_MAX)throw std::runtime_error("sky file size");
        std::vector<uint8_t> data(bytes);
        if(!std::ifstream(argv[1],std::ios::binary).read(reinterpret_cast<char*>(data.data()),bytes))throw std::runtime_error("sky input");
        auto read=[&](uint32_t off,void* p,size_t n){
            if(off>bytes || n>bytes-off)return false;
            memcpy(p,data.data()+off,n);return true;
        };
        Reader reader;
        if(!reader.open(bytes,read,checksum))throw std::runtime_error("sky header");
        Header h;read(0,&h,sizeof(h));
        if(points || exact){
            double lon,lat;std::string name;int rows=0;
            std::cout<<'{';
            while(std::cin>>name>>lon>>lat){
                if(name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos ||
                   !(fabs(lon)<180 && fabs(lat)<85))throw std::runtime_error("site input");
                double x=(lon-9)*111320*.6807208689589178/Step,y=(lat-47.1)*111132/Step;
                double best=4;Profile found{};
                if(exact){
                    if(!reader.lookup(lround(x),lround(y),found,read,checksum)){
                        if(rows++)std::cout<<',';
                        std::cout<<'"'<<name<<"\":null";
                        continue;
                    }
                    best=0;
                }else for(int i=lround(x)-2;i<=lround(x)+2;++i)for(int j=lround(y)-2;j<=lround(y)+2;++j){
                    Profile p;double d=(i-x)*(i-x)+(j-y)*(j-y);
                    if(d<best && reader.lookup(i,j,p,read,checksum)){found=p;best=d;}
                }
                if(best==4)throw std::runtime_error("no rail cell near "+name);
                if(!exact)std::cerr<<name<<": offset in chart metres "<<sqrt(best)*Step<<'\n';
                if(rows++)std::cout<<',';
                std::cout<<'"'<<name<<"\":[";
                for(int d=0;d<Directions;++d)std::cout<<(d?",":"")<<unsigned(found.degrees[d]);
                std::cout<<']';
            }
            std::cout<<"}\n";return rows?0:1;
        }
        uint64_t cursor=512*(1+h.pages()),sites=0,blocks=0;
        for(uint32_t page=0;page<h.pages();++page){
            Directory dir;
            if(!read(512*(1+page),&dir,sizeof(dir)) || dir.page!=page || checksum(reinterpret_cast<uint8_t*>(&dir),508)!=dir.crc)
                throw std::runtime_error("sky directory");
            for(unsigned k=0;k<126;++k){
                if(!dir.offset[k])continue;
                uint32_t b=page*126+k;Block block;
                if(b>=h.rows*h.cols || dir.offset[k]!=cursor || !read(cursor,&block,sizeof(block)) || block.index!=b)
                    throw std::runtime_error("sky block");
                cursor+=sizeof(block);++blocks;
                auto count=sites;
                for(int j=0;j<32;++j){
                    unsigned bits=block.bits[j];
                    while(bits){
                        int i=__builtin_ctz(bits);bits&=bits-1;
                        int x=h.x0+32*int(b%h.cols)+i,y=h.y0+32*int(b/h.cols)+j;
                        Profile p;
                        if(!reader.lookup(x,y,p,read,checksum) || cursor+sizeof(p)>bytes || memcmp(&p,data.data()+cursor,sizeof(p)))
                            throw std::runtime_error("sky profile");
                        cursor+=sizeof(p);++sites;
                    }
                }
                if(count==sites)throw std::runtime_error("empty block");
            }
        }
        if(!sites || cursor!=bytes)throw std::runtime_error("sky extent");
        std::cout<<"{\"checked_sites\":"<<sites<<",\"blocks\":"<<blocks<<",\"bytes\":"<<cursor<<"}\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
