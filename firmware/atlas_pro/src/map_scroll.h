// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "map_camera.h"

namespace badge {
// Each cell covers 4 by 4 source pixels. The two spare rows and columns
// allow a neighbourhood check at either edge. A byte is empty when every
// reachable source cell is white.
struct GroundIndex {
    static constexpr int Stride=MapRows/4+2,Width=540/4+2;
    uint8_t marks[Stride*Width];
    unsigned filled=0;
    __attribute__((optimize("O3"))) void build(const uint8_t* src){
        memset(marks,0,sizeof(marks));filled=0;
        for(int i=1;i<Width-1;++i){
            auto col=src+(i-1)*4*field::Stride;
            auto at=marks+i*Stride+1;
            for(int j=0;j<MapRows/8;++j){
                unsigned bits=col[j]|col[j+field::Stride]|col[j+2*field::Stride]|col[j+3*field::Stride];
                if(bits&240)at[2*j]=1;
                if(bits&15)at[2*j+1]=1;
            }
        }
        // Keep the source flags in bit 0 and the expanded flags in bit 1.
        for(int i=1;i<Width-1;++i){
            auto at=marks+i*Stride+1;
            for(int j=0;j<MapRows/4;++j)if(at[j]&1){
                for(int d=-Stride;d<=Stride;d+=Stride){
                    at[j+d-1]|=2;at[j+d]|=2;at[j+d+1]|=2;
                }
            }
        }
        for(auto v:marks)filled+=v!=0;
    }
    bool sparse()const{return filled<sizeof(marks)*3/4;}
};
// Keep the sheet that was under the finger. Translate it by packed bytes. The field
// renderer supplies newly exposed ground. Labels stay upright on a rotated final sheet.
struct ScrollSheet {
    uint8_t* saved=nullptr;Page page{};int rows=0;bool locator=false;
    void forget(){rows=0;}
    void capture(const uint8_t* from,Page p,int height,bool hadLocator){
        if(rows || !from)return;
        if(!saved)saved=static_cast<uint8_t*>(ps_malloc(field::Plane));
        if(saved){memcpy(saved,from,field::Plane);page=p;rows=height;locator=hadLocator;}
    }
    // Pinch and rotate the captured map without starting an SD session.
    // Inverse mapping keeps the target pixel grid full. The release redraw
    // replaces the preview with upright labels and the correct tile level.
    __attribute__((optimize("O3"))) bool transform(uint8_t* to,const Page& camera,int height,
            const uint8_t* terrain=nullptr,const GroundIndex* index=nullptr)const{
        if(!saved || !rows || height<=0 || height>MapRows || !(page.scale>0))return false;
        if(!terrain && translate(to,camera,height))return true;
        auto source=terrain?terrain:saved;
        auto at=page.pixel({float(camera.x),float(camera.y)});
        float zoom=camera.scale/page.scale;
        float co=zoom*(camera.ux*page.ux+camera.uy*page.uy);
        float si=zoom*(camera.ux*page.uy-camera.uy*page.ux);
        // Once the whole source fits in one pixel, keep the target clear.
        if(!(zoom>0))return false;
        if(zoom>1001)return true;
        constexpr int unit=2048;
        int dx=int(lroundf(-si*unit)),dy=int(lroundf(co*unit));
        int bottom=Locate.y+Locate.h;
        // The middle of eight consecutive samples is at most 3.5 steps
        // from either end. Restrict the skip to a radius of four pixels.
        bool sparse=index && index->sparse() && std::max(std::abs(dx),std::abs(dy))*7<=8*unit;
        int mx=(7*dx)>>1,my=(7*dy)>>1;
        for(int x=0;x<540;++x){
            int start=x>=Locate.x && x<Locate.x+Locate.w?bottom:0;
            float ax=at.x+(x-270)*co,ay=at.y+(x-270)*si;
            // Skip a column if the projected line cannot reach the source.
            if(std::abs(ax-270)>270+MapRows*.5f*fabsf(si)+1 ||
               std::abs(ay-MapRows*.5f)>MapRows*.5f*(1+fabsf(co))+1)continue;
            auto col=to+(539-x)*field::Stride;
            int a=int(lroundf(ax*unit))+unit/2+(start-MapRows/2)*dx;
            int b=int(lroundf(ay*unit))+unit/2+(start-MapRows/2)*dy;
            // The clean terrain has no controls to mask. Compute all eight
            // output bits in registers. Two endpoint tests cover each group.
            int y=start;
            if(terrain){
                for(;y<height && (y&7);++y,a+=dx,b+=dy){
                    if(unsigned(a)>=540*unit || unsigned(b)>=unsigned(rows*unit))continue;
                    unsigned sx=unsigned(a)/unit,sy=unsigned(b)/unit;
                    uint8_t mask=uint8_t(128>>(y&7));
                    bool set=source[(539-sx)*field::Stride+sy/8]&(128>>(sy&7));
                    col[y/8]=(col[y/8]&~mask)|(set?mask:0);
                }
                for(;y+8<=height;y+=8,a+=8*dx,b+=8*dy){
                    auto valid=[&](int i){return unsigned(a+i*dx)<540*unit && unsigned(b+i*dy)<unsigned(rows*unit);};
                    // Arduino defines bit(i) as a shift. Keep the sampler name distinct.
                    auto sourceBit=[&](int i){
                        unsigned ax=unsigned(a+i*dx)/unit,by=unsigned(b+i*dy)/unit;
                        return unsigned(source[(539-ax)*field::Stride+by/8]>>(7-(by&7)))&1;
                    };
                    if(valid(0) && valid(7)){
                        if(sparse){
                            unsigned i=135-unsigned(a+mx)/(4*unit),j=1+unsigned(b+my)/(4*unit);
                            if(!index->marks[i*GroundIndex::Stride+j]){col[y/8]=0;continue;}
                        }
                        col[y/8]=(sourceBit(0)<<7)|(sourceBit(1)<<6)|(sourceBit(2)<<5)|(sourceBit(3)<<4)|
                                 (sourceBit(4)<<3)|(sourceBit(5)<<2)|(sourceBit(6)<<1)|sourceBit(7);
                    }else if(std::max(a,a+7*dx)>=0 && std::min(a,a+7*dx)<540*unit &&
                             std::max(b,b+7*dy)>=0 && std::min(b,b+7*dy)<rows*unit){
                        for(int i=0;i<8;i++)if(valid(i)){
                            uint8_t mask=uint8_t(128>>i);
                            col[y/8]=(col[y/8]&~mask)|(sourceBit(i)?mask:0);
                        }
                    }
                }
            }
            for(;y<height;++y,a+=dx,b+=dy){
                if(unsigned(a)>=540*unit || unsigned(b)>=unsigned(rows*unit))continue;
                int sx=a/unit,sy=b/unit;
                if(!terrain && ((sx<129 && sy<32) || (locator && sy<bottom && sx>=Locate.x && sx<Locate.x+Locate.w)))continue;
                uint8_t mask=uint8_t(128>>(y%8));
                if(source[(539-sx)*field::Stride+sy/8]&(128>>(sy%8)))col[y/8]|=mask;
                else col[y/8]&=~mask;
            }
        }
        return true;
    }
    bool translate(uint8_t* to,const Page& camera,int height)const{
        if(!saved || !rows || fabsf(camera.scale-page.scale)>1e-5f || fabsf(camera.ux-page.ux)>1e-5f || fabsf(camera.uy-page.uy)>1e-5f)return false;
        auto mid=page.pixel({float(camera.x),float(camera.y)});
        int dx=int(lroundf(mid.x-270)),dy=int(lroundf(mid.y-MapRows*.5f));
        int lo=std::max(0,-dx),hi=std::min(540,540-dx);
        if(hi<=lo || dy>=rows || dy<=-height)return false;
        for(int x=lo;x<hi;++x){int sx=x+dx;
            int top=sx<129?32:0; // source flag
            if(locator && sx>=Locate.x && sx<Locate.x+Locate.w)top=Locate.y+Locate.h;
            int start=std::max(0,top-dy),end=std::min(height,rows-dy);
            if(x>=Locate.x && x<Locate.x+Locate.w)start=std::max(start,Locate.y+Locate.h);
            // Leave up to seven edge pixels from the newly rendered map.
            int b=(start+7)/8,limit=end/8;if(b>=limit)continue;
            auto d=to+(539-x)*field::Stride+b;auto s=saved+(539-sx)*field::Stride+(b*8+dy)/8;int shift=(b*8+dy)%8;
            if(!shift)memcpy(d,s,limit-b);
            else for(;b<limit;++b,++s)*d++=uint8_t(unsigned(s[0])<<shift | unsigned(s[1])>>(8-shift));
        }
        return true;
    }
};

// The application owns the job until finish(). Only the terrain pass runs on
// core 0. Panel transfers can preempt this worker at any time. All SD access,
// touch state, stroke projection and the final composite stay on the loop core.
class GroundPass {
#ifdef ARDUINO_ARCH_ESP32
    TaskHandle_t task=nullptr;
    SemaphoreHandle_t done=nullptr;
    const ScrollSheet* src=nullptr;const uint8_t* ground=nullptr;const GroundIndex* index=nullptr;
    uint8_t* out=nullptr;Page page{};int rows=0;
    void run(){
        for(;;){
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            ok=src->transform(out,page,rows,ground,index);
            xSemaphoreGive(done);
        }
    }
#endif
    bool ok=false,parallel=false;
public:
    void start(const ScrollSheet& sheet,uint8_t* dst,const Page& camera,int height,const uint8_t* terrain,const GroundIndex* mask,bool split){
        parallel=false;
#ifdef ARDUINO_ARCH_ESP32
        if(split && xPortGetCoreID()==1){
            if(!done)done=xSemaphoreCreateBinary();
            if(done && !task)xTaskCreatePinnedToCore([](void* p){static_cast<GroundPass*>(p)->run();},
                    "map_ground",4096,this,2,&task,0);
            if(task){
                src=&sheet;ground=terrain;index=mask;out=dst;page=camera;rows=height;parallel=true;
                xTaskNotifyGive(task);return;
            }
        }
#else
        (void)split;
#endif
        ok=sheet.transform(dst,camera,height,terrain,mask);
    }
    bool finish(){
#ifdef ARDUINO_ARCH_ESP32
        if(parallel)xSemaphoreTake(done,portMAX_DELAY);
#endif
        return ok;
    }
};
}
