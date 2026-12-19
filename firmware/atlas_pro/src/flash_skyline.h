// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <climits>
#include "elevation.h"
#include "ride_flight.h"
#include "../../../tools/ridebook/sky_arc.hpp"
#include "../../../tools/ridebook/rail_view.hpp"

namespace badge {
// Walk the rays in order of tile distance. Each ray moves monotonically away from its start tile.
// A step decodes at most one flash tile, regardless of the number of candidate locations.
class FlashHorizon {
    enum { Step=90, First=3, Last=166, Side=ElevGrid::Side };
    struct Ray {
        int16_t dx,dy; // one 90 m step, in chart metres times 128
        uint8_t at;
        float rise;
        int east(int x)const{return x+((at*dx+64)>>7);}
        int north(int y)const{return y+((at*dy+64)>>7);}
    } rays[72];
    int x=0,y=0,base=0;
    bool starting=false;
    static int tile(int p){return p>=0?p/Side:-1-((-p-1)/Side);}
    static int height(const ElevGrid& g,int x,int y){
        int i=(x-g.x+g.cell/2)/g.cell,j=(y-g.y+g.cell/2)/g.cell;
        return g.height(i,j);
    }
public:
    uint8_t angles[72]{},valid=0;
    bool active=false;
    void reset(){active=starting=false;valid=0;memset(angles,255,sizeof(angles));}
    void begin(float u,float v,const bool* needed=nullptr){
        reset();
        if(!(fabsf(u)<1000000 && fabsf(v)<1000000))return;
        x=96*lroundf(u/96);y=96*lroundf(v/96);
        starting=active=true;
        float east=.68072087f/cosf((47.1f+y/111132.f)*ridebook::sky::Rad);
        for(int i=0;i<72;++i){
            if(needed && !needed[i]){rays[i].at=Last+1;continue;}
            float a=i*5*ridebook::sky::Rad;
            rays[i]={int16_t(lroundf(Step*128*east*sinf(a))),int16_t(lroundf(Step*128*cosf(a))),First,0};
        }
    }
    bool next(int& tx,int& ty){
        if(!active)return false;
        int cx=tile(x),cy=tile(y);
        if(starting){tx=cx;ty=cy;return true;}
        int best=INT_MAX;
        for(auto& ray:rays)if(ray.at<=Last){
            int a=tile(ray.east(x)),b=tile(ray.north(y));
            int d=abs(a-cx)+abs(b-cy);
            if(d<best){best=d;tx=a;ty=b;}
        }
        if(best==INT_MAX)active=false;
        return active;
    }
    void consume(int tx,int ty,const ElevGrid* grid){
        if(!active)return;
        if(starting){
            if(tile(x)!=tx || tile(y)!=ty)return;
            int h=grid?height(*grid,x,y):INT16_MIN;
            if(h==INT16_MIN){active=false;return;}
            base=4*h+2;starting=false;
        }
        for(int i=0;i<72;++i){
            auto& ray=rays[i];
            while(ray.at<=Last){
                int u=ray.east(x),v=ray.north(y);
                if(tile(u)!=tx || tile(v)!=ty)break;
                int h=grid?height(*grid,u,v):INT16_MIN;
                if(h==INT16_MIN){ray.at=Last+1;break;}
                float d=Step*ray.at;
                ray.rise=std::max(ray.rise,(4*h-base)/d-d/12742000.f);
                if(++ray.at>Last){angles[i]=uint8_t(lroundf(atanf(ray.rise)/ridebook::sky::Rad));++valid;}
            }
        }
    }
};

// Type 16: keep the original GSV readings for replay, including blank C/N0 and missing directions.
// The live host can re-evaluate these samples at positions other than the badge's best guess.
class SkyChannels {
    static constexpr unsigned PerRow=13;
    uint32_t data[3*PerRow];
    uint8_t n=0,sent=0;
public:
    static constexpr unsigned MaxRows=3;
    void reset(){n=sent=0;}
    bool more()const{return sent*PerRow<n;}
    void add(unsigned group,unsigned sv,unsigned az,unsigned el,unsigned cn,bool blank){
        if(group>1 || !sv || sv>255 || az>361 || el>90 || cn>99 || n==MaxRows*PerRow)return;
        data[n++]=sv | (az<<8) | (el<<17) | ((blank?127u:cn)<<24) | (group<<31);
    }
    FlightRow pop(const FlightRow& sample,uint8_t seen){
        static_assert(offsetof(FlightRow,tod)==16 && 16+4*PerRow<=offsetof(FlightRow,kind));
        FlightRow r;r.boot=sample.boot;r.ms=sample.ms;r.utc=sample.utc;
        r.kind=16;r.flags=1;r.groups=(n+PerRow-1)/PerRow;r.listed=n;r.view=seen;
        unsigned i=sent*PerRow;r.sigma=sent++;
        memcpy(reinterpret_cast<uint8_t*>(&r)+16,data+i,4*std::min<unsigned>(PerRow,n-i));
        return r;
    }
};

struct ShadowCounts {
    uint8_t clear=0,strongClear=0,silentClear=0,blocked=0,strongBlocked=0,silentBlocked=0;
    void add(ridebook::sky::Exposure exposure,unsigned power){
        if(exposure==ridebook::sky::Exposure::Clear){++clear;strongClear+=power>=25;silentClear+=!power;}
        if(exposure==ridebook::sky::Exposure::Blocked){++blocked;strongBlocked+=power>=25;silentBlocked+=!power;}
    }
};
static_assert(sizeof(ShadowCounts)==6);

class FlashSkyline {
    struct Direction {
        uint16_t az;uint8_t el,guard,cn;
        bool useful(float missing)const{return (cn>0 || missing>0) && el<90;} // zenith has no azimuth
    };
    Direction directions[64];
    ElevGrid grid; // independent of the renderer's working tile
public:
    FlashHorizon sites[3]; // estimated site, 2 km down-chain, 2 km up-chain
    // All usable directions at the centre, then only opposite calls vs -2 km, +2 km and rotated sky.
    ShadowCounts result[4];
    uint8_t n=0,forecasts=0,tiles=0;
    // Some receivers explicitly list untracked directions. A missing
    // direction in a partial serial scan has no such meaning.
    float missingPower=0;
    void reset(){
        n=forecasts=tiles=0;
        for(auto& s:sites)s.reset();
        for(auto& r:result)r={};
    }
    void add(unsigned az,unsigned el,unsigned power,unsigned guard=0){
        if(n>=64 || az>360 || !el || el>90 || power>99 || guard>10)return;
        directions[n++]={uint16_t(az),uint8_t(el),uint8_t(guard),uint8_t(power)};
        forecasts+=guard>0;
    }
    bool collect(Terrain& relief,FlashHorizon* h,unsigned count){
        int x=0,y=0;
        for(unsigned i=0;i<count;++i)if(h[i].next(x,y)){
            // Avoid Terrain::load: its last resort on the Europe image is a card read.
            bool ok=relief.detail.load(x,y,grid) || relief.core.load(x,y,grid);
            for(unsigned j=0;j<count;++j)h[j].consume(x,y,ok?&grid:nullptr);
            ++tiles;return false;
        }
        return true;
    }
    // Trace only the cones around reported signals.
    bool rays(bool (&needed)[72])const{
        bool any=false;
        for(unsigned i=0;i<n;++i){
            auto& d=directions[i];if(!d.useful(missingPower))continue;
            ridebook::sky::Bearing b{float(d.az),float(d.el),float(d.guard)};
            int width=b.radius(),k=lroundf(b.az/5);
            for(int j=-width;j<=width;++j)needed[(k+j+72)%72]=true;
            any=true;
        }
        return any;
    }
    unsigned compare(const FlashHorizon* h,ridebook::RailView& panel)const{
        return contrast(h,panel.count,panel.vote);
    }
    // All branches use one angular reference, even if the whole first
    // branch can see a satellite and the second is in shadow.
    template<class Horizon> unsigned contrast(const Horizon* h,unsigned count,float* votes)const{
        using namespace ridebook::sky;
        constexpr unsigned MaxSites=rail_limits::services*ridebook::RailView::Sites;
        if(count>MaxSites)return 0;
        unsigned signals=0;
        for(unsigned i=0;i<n && count;++i){
            auto& d=directions[i];if(!d.useful(missingPower))continue;
            Bearing b{float(d.az),float(d.el),float(d.guard)};
            float visible[MaxSites]{},sum=0;
            unsigned known=0;int width=b.radius(),k=lroundf(b.az/5);
            // Average a smooth angular margin over the bearing cone.
            // Forecast age increases both its width and vertical error.
            float scale=5+b.guard;
            for(unsigned j=0;j<count;++j){
                float score=0;int rays=0;
                for(int r=-width;r<=width;++r){
                    auto height=h[j].angles[(k+r+72)%72];if(height>90)continue;
                    float m=b.el-height;
                    score+=m/sqrtf(m*m+scale*scale);++rays;
                }
                visible[j]=rays?score/rays:NAN;
                if(rays){sum+=visible[j];++known;}
            }
            if(known<2)continue;
            float mean=sum/known,power=d.cn*d.cn;
            bool contrast=false;
            for(unsigned j=0;j<count;++j)if(std::isfinite(visible[j])){
                float delta=visible[j]-mean;
                votes[j]+=delta*(d.cn?power/(power+20*20):-missingPower);
                contrast|=fabsf(delta)>.00001f;
            }
            signals+=contrast;
        }
        return signals;
    }
    bool step(Terrain& relief){
        if(!collect(relief,sites,3))return false;
        return score();
    }
    bool score(){
        using namespace ridebook::sky;
        for(auto& counts:result)counts={};
        for(unsigned i=0;i<n;++i){
            auto& d=directions[i];
            Bearing b{float(d.az),float(d.el),float(d.guard)};
            auto centre=b.exposure(sites[0].angles);
            if(centre==Exposure::Unknown)continue;
            result[0].add(centre,d.cn);
            for(unsigned j=1;j<4;++j){
                if(j==3)b.az=(d.az+180)%360;
                auto other=b.exposure(sites[j==3?0:j].angles);
                if(other!=Exposure::Unknown && centre!=other)result[j].add(centre,d.cn);
            }
        }
        return true;
    }
    // Type 15. Preserve the sample tick and coordinates. Keep the 24 counters in bytes 40..63.
    void pack(FlightRow& r,uint32_t elapsedMs,uint32_t totalUs,uint32_t peakUs,uint8_t seen)const{
        static_assert(offsetof(FlightRow,prior)==40 && offsetof(FlightRow,line)==40+sizeof(result));
        memcpy(reinterpret_cast<uint8_t*>(&r)+40,result,sizeof(result));
        r.date=totalUs;r.station=peakUs;r.quality=tiles;
        r.signal=sites[0].valid;r.good=sites[1].valid;r.used=sites[2].valid;
        r.kind=15;r.sigma=1;r.groups=forecasts;r.listed=n;r.view=seen;
        r.fourth=std::min(127u,elapsedMs/100);
    }
};
} // namespace badge
