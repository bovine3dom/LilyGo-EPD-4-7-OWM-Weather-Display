// SPDX-License-Identifier: GPL-3.0-only
// Build 5 degree horizons along all mapped surface rail edges. Read only the local height and rail exports.
#include "sky_tiles.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <zlib.h>
#ifdef _OPENMP
#include <omp.h>
#endif
using namespace field::sky;
namespace fs=std::filesystem;
constexpr double Rad=3.141592653589793/180, Lat0=47.1, My=111132, Mx=111320*.6807208689589178;
struct Grid {char magic[4];int32_t x0,y0;uint32_t width,height;};
static_assert(sizeof(Grid)==20);
struct File {
    size_t n; const uint8_t* data;
    explicit File(const char* path):n(fs::file_size(path)){
        int fd=open(path,O_RDONLY);
        if(fd<0)throw std::runtime_error("open input");
        data=static_cast<const uint8_t*>(mmap(nullptr,n,PROT_READ,MAP_PRIVATE,fd,0));close(fd);
        if(data==MAP_FAILED)throw std::runtime_error("map input");
    }
    ~File(){munmap(const_cast<uint8_t*>(data),n);}
};
uint32_t checksum(const uint8_t* p,size_t n){return crc32(0,p,n);}
template<class T> void emit(std::ofstream& f,T& r){
    r.crc=checksum(reinterpret_cast<const uint8_t*>(&r),sizeof(r)-4);
    f.write(reinterpret_cast<const char*>(&r),sizeof(r));
}
struct Ray {
    struct Sample {int x,y;float inv,curve;};
    std::array<Sample,164> samples;
    void start(double az,double lat){
        double east=sin(az*Rad)*cos(Lat0*Rad)/cos(lat*Rad),north=cos(az*Rad);
        for(unsigned j=0;j<samples.size();++j){
            double d=270+90*j;
            samples[j]={int(lround(east*d/Step)),int(lround(north*d/Step)),float(1/d),float(d*d/(2*6371000.))};
        }
    }
    uint8_t angle(const Grid& g,const int16_t* z,int x,int y)const{
        const int16_t* centre=z+size_t(y)*g.width+x;
        if(*centre==INT16_MIN)return Unknown;
        float base=4*int(*centre)+2,high=0;
        for(auto& p:samples){
            int i=x+p.x,j=y+p.y;
            if(unsigned(i)>=g.width || unsigned(j)>=g.height)return Unknown;
            int h=z[size_t(j)*g.width+i];
            if(h==INT16_MIN)return Unknown;
            high=std::max(high,(4*h-base-p.curve)*p.inv);
        }
        return uint8_t(lround(atan(high)/Rad));
    }
};
// Walk every crossed nearest-vertex cell, including the two ends of long OSM edges.
void mark(std::vector<Block>& blocks,const Header& h,const int32_t* e){
    auto x=[](double lon){return (lon/1e5-9)*Mx/Step+.5;};
    auto y=[](double lat){return (lat/1e5-Lat0)*My/Step+.5;};
    double u=x(e[0]),v=y(e[1]),a=x(e[2]),b=y(e[3]);
    int i=floor(u),j=floor(v),endx=floor(a),endy=floor(b),dx=a>u?1:-1,dy=b>v?1:-1;
    for(;;){
        uint32_t k;
        if(h.key(i,j,k))blocks[k>>10].bits[(k>>5)&31]|=1u<<(k&31);
        if(i==endx && j==endy)break;
        if(i==endx){j+=dy;continue;}
        if(j==endy){i+=dx;continue;}
        double tx=(i+(dx>0)-u)/(a-u),ty=(j+(dy>0)-v)/(b-v);
        if(tx<=ty)i+=dx;
        if(ty<=tx)j+=dy;
    }
}
void build(const char* rows,const char* spool,const char* dst){
    File terrain(rows),edges(spool);
    Grid g;
    if(terrain.n<sizeof(g))throw std::runtime_error("short grid");
    memcpy(&g,terrain.data,sizeof(g));
    if(memcmp(g.magic,"SGR1",4) || !g.width || !g.height || g.width>100000 || g.height>100000 ||
       (g.width|g.height)%32 || size_t(g.width)*g.height>(1ULL<<32) || terrain.n!=sizeof(g)+size_t(g.width)*g.height*2 ||
       g.x0< -100000 || g.x0>100000 || g.y0< -60000 || g.y0+double(g.height)>42000 || edges.n%33)
        throw std::runtime_error("check grid and spool");
    auto z=reinterpret_cast<const int16_t*>(terrain.data+sizeof(g));
    Header h{};memcpy(h.magic,"SKY1",4);h.x0=g.x0;h.y0=g.y0;h.cols=g.width/32;h.rows=g.height/32;
    std::vector<Block> blocks(h.cols*h.rows);
    std::vector<Directory> pages(h.pages());
    for(size_t p=0;p<pages.size();++p)pages[p].page=p;
    uint64_t open=0;
    for(size_t p=0;p<edges.n;p+=33){
        if(edges.data[p+32]&8)continue;
        int32_t e[4];memcpy(e,edges.data+p+16,16);
        mark(blocks,h,e);++open;
    }
    if(fs::exists(dst))throw std::runtime_error("choose a new output file");
    std::ofstream out(dst,std::ios::binary);out.exceptions(std::ios::badbit|std::ios::failbit);
    out.seekp(512*(1+pages.size()));
    uint64_t total=0,partial=0,voids=0,nblocks=0;
    for(uint32_t by=0;by<h.rows;++by){
        std::vector<Profile> row;
        for(uint32_t bx=0;bx<h.cols;++bx){
            auto b=by*h.cols+bx;
            for(unsigned j=0;j<32;++j){
                unsigned bits=blocks[b].bits[j];
                while(bits){
                    Profile p{};p.key=b*1024+j*32+__builtin_ctz(bits);row.push_back(p);bits&=bits-1;
                }
            }
        }
        if(row.empty())continue;
        Ray rays[Directions];
        for(int i=0;i<Directions;++i)rays[i].start(5*i,Lat0+(h.y0+int(by)*32+16)*Step/My);
        #pragma omp parallel for schedule(static)
        for(size_t i=0;i<row.size();++i){
            auto& p=row[i];int x=((p.key>>10)%h.cols)*32+(p.key&31),y=by*32+((p.key>>5)&31);
            for(int d=0;d<Directions;++d)p.degrees[d]=rays[d].angle(g,z,x,y);
        }
        for(auto& p:row){
            auto b=p.key>>10;auto& off=pages[b/126].offset[b%126];
            if(!off){
                if(uint64_t(out.tellp())>UINT32_MAX-100000)throw std::runtime_error("horizon pack overflow");
                off=out.tellp();blocks[b].index=b;emit(out,blocks[b]);++nblocks;
            }
            auto missing=std::count(p.degrees,p.degrees+Directions,Unknown);
            voids+=missing==Directions;partial+=missing>0 && missing<Directions;
            emit(out,p);++total;
        }
    }
    if(!total)throw std::runtime_error("empty rail grid");
    h.bytes=out.tellp();out.seekp(0);emit(out,h);
    for(auto& d:pages)emit(out,d);
    out.close();
    std::cout<<"{\"surface_edges\":"<<open<<",\"blocks\":"<<nblocks<<",\"sites\":"<<total
             <<",\"partial\":"<<partial<<",\"void\":"<<voids<<",\"bytes\":"<<h.bytes<<"}\n";
}
int main(int argc,char** argv){
    if(argc!=4){std::cerr<<"sky_pack GRID.sgr edges.bin NEW.sky\n";return 2;}
    #ifdef _OPENMP
    const char* workers=getenv("SOGOTF_THREADS");
    omp_set_num_threads(workers?std::max(1,atoi(workers)):1);
    #endif
    try{build(argv[1],argv[2],argv[3]);return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
