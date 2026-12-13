// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <Arduino.h>
#include <esp32s3/rom/miniz.h>
#include "portrait_ink.h"

#if defined(H752_EUROPE)
extern const uint8_t book_start[] asm("_binary_ui_bin_start"),book_end[] asm("_binary_ui_bin_end");
#elif defined(H752_RAIL_BOOK)
extern const uint8_t book_start[] asm("_binary_book_flash_bin_start"),book_end[] asm("_binary_book_flash_bin_end");
#else
extern const uint8_t book_start[] asm("_binary_book_bin_start"),book_end[] asm("_binary_book_bin_end");
#endif
namespace badge {
template<class T> T val(const uint8_t* p) {T t;memcpy(&t,p,sizeof(t));return t;}
struct Part {const uint8_t* p=nullptr;size_t len=0;};
struct Page {
    int32_t x,y;float scale,ux,uy,s;int32_t dir;uint32_t off,len;
    field::V pixel(field::V w) const{return {270+((w.x-x)*uy-(w.y-y)*ux)/scale,MapRows*.5f-((w.x-x)*ux+(w.y-y)*uy)/scale};}
    field::V panelDir(field::V v) const{return {-v.x*ux-v.y*uy,-v.x*uy+v.y*ux};}
};
static_assert(sizeof(Page)==36,"portrait page format");
struct Location {float s=-1;int dir=1;float lateral2=INFINITY;};
// Search a physically reachable interval along the actual polyline, including both sides of a bend.
// A cross-track error changes the weight of the measured chain. It cannot place a train beside the line.
struct RailBand {float centre,lo,hi,spread,sigma;field::V xy,course;int dir;};
template<class Chain,class XY> Location alongRail(unsigned n,Chain chain,XY point,const RailBand& b){
    Location best;float cost=INFINITY;if(n<2)return best;
    unsigned l=0,h=n-1;while(h-l>1){unsigned m=(l+h)/2;if(chain(m)<=b.lo)l=m;else h=m;}
    for(unsigned j=l;j+1<n;++j){float a=chain(j),z=chain(j+1);if(a>b.hi)break;
        auto p=point(j),d=point(j+1)-p;float dd=field::dot(d,d);if(dd<.01f || z<=a || z<b.lo)continue;
        float t=std::clamp(field::dot(b.xy-p,d)/dd,std::max(0.f,(b.lo-a)/(z-a)),std::min(1.f,(b.hi-a)/(z-a)));
        auto err=b.xy-(p+d*t);float d2=field::dot(err,err),s=a+t*(z-a),delta=(s-b.centre)/b.spread;
        float alignment=field::dot(b.course,d)*(b.dir/std::sqrt(dd));
        float score=2*log1pf(d2/(2*b.sigma*b.sigma))+.5f*delta*delta+(alignment<0?-3*alignment:0);
        if(score<cost){best={s,b.dir,d2};cost=score;}}
    return best;
}
class Book {
    Part vert,edges,bins,refs,proj,route,pages,images,font,demo,ridx,schedule,face24,face32;
    uint32_t *offsets=nullptr,*adj=nullptr;
    uint16_t* adj16=nullptr;uint8_t* routeBits=nullptr;
    // Only call for a writable, expanded section. The offset directory stays 32-bit.
    // EDGE contains two node IDs and a flag byte. EIDS contains one edge ID.
    static bool packIds(Part& part,unsigned stride,unsigned limit){
        auto raw=const_cast<uint8_t*>(part.p);
        size_t used=0;
        for(size_t at=0;at<part.len;at+=stride){
            for(unsigned k=0;k<stride/4;++k){
                uint32_t id=val<uint32_t>(raw+at+4*k);
                if(id>=limit || id>UINT16_MAX)return false;
                uint16_t compact=uint16_t(id);
                memcpy(raw+used,&compact,2);used+=2;
            }
            if(stride==9)raw[used++]=raw[at+8];
        }
        auto small=static_cast<uint8_t*>(ps_realloc(raw,used));
        part={small?small:raw,used};return true;
    }
    Part section(const char* tag){
        size_t bytes=size_t(book_end-book_start);if(bytes<8)return {};unsigned n=val<uint16_t>(book_start+6);
        if(bytes<8+16*n || memcmp(book_start,"FATL\1\0",6))return {};
        for(unsigned i=0;i<n;++i){auto e=book_start+8+16*i;if(memcmp(e,tag,4))continue;
            unsigned off=val<uint32_t>(e+4),len=val<uint32_t>(e+8);if(off<=bytes && len<=bytes-off)return {book_start+off,len};}
        return {};
    }
    Part lookup(const char* plain,const char* compressed,size_t limit,unsigned delta=0){
        Part p=section(plain);if(p.p)return p;p=section(compressed);if(p.len<9)return {};
        unsigned n=val<uint32_t>(p.p);if(!n || n>limit)return {};auto b=static_cast<uint8_t*>(ps_malloc(n));
        if(!b || tinfl_decompress_mem_to_mem(b,n,p.p+4,p.len-4,TINFL_FLAG_PARSE_ZLIB_HEADER)!=n){free(b);return {};}
        if(compressed[0]=='C'){
            // The final column block can contain fewer complete records.
            if(!delta || delta>1024 || n%delta){free(b);return {};}
            const unsigned block=1024-1024%delta;
            auto scratch=static_cast<uint8_t*>(ps_malloc(block));
            if(!scratch){free(b);return {};}
            for(unsigned base=0;base<n;base+=block){
                unsigned size=std::min(block,n-base),k=0;
                memcpy(scratch,b+base,size);
                for(unsigned j=0;j<delta;++j)for(unsigned i=j;i<size;i+=delta)b[base+i]=scratch[k++];
            }
            free(scratch);
        }
        if(delta)for(unsigned i=delta;i<n;++i)b[i]+=b[i-delta];
        return {b,n}; // boot-lifetime, like the adjacency index
    }
public:
    Part diagnostic(const char* tag){
        if(!memcmp(tag,"PATH",4) && route.p)return route;
        if(!memcmp(tag,"F024",4)){if(!face24.p)face24=lookup("F024","ZF24",3420);return face24;}
        if(!memcmp(tag,"F032",4)){if(!face32.p)face32=lookup("F032","ZF32",6080);return face32;}
        if(memcmp(tag,"SCHD",4))return section(tag);
        if(!schedule.p)schedule=lookup("SCHD","ZTIM",150000);
        return schedule;
    }
    Part annualTimetable(){return lookup("YEAR","ZYER",150000);}
    Part replayTrace(){return lookup("RPLY","ZRPL",64*1024);}
    Part stationPlaces(){return lookup("PLCS","ZPLC",512*1024);}
    Part serviceEnds(){return lookup("ENDS","ZEND",350000);}
    bool beginUI(){
        proj=section("PROJ");font=section("FONT");
        return proj.len==32 && font.len==95*16;
    }
    bool begin(){
        vert=lookup("VERT","CVRT",700000,8);
        if(!vert.p)vert=lookup("VERT","DVRT",700000,8);
        if(!vert.p)vert=lookup("VERT","ZVRT",700000);
        edges=lookup("EDGE","CEDG",800000,9);
        if(!edges.p)edges=lookup("EDGE","DEDG",800000,9);
        if(!edges.p)edges=lookup("EDGE","ZEDG",800000);
        bins=lookup("BINS","DBNS",100000,12);refs=lookup("EIDS","DIDS",500000,4);if(!refs.p)refs=lookup("EIDS","ZIDS",500000);proj=section("PROJ");
        route=lookup("PATH","DPTH",150000,12);pages=section("PRT2");images=section("IMGS");font=section("FONT");demo=section("DEMO");ridx=lookup("RIDX","DRIX",150000,8);
        size_t n=vert.len/8,m=edges.len/9;
        if(!n || !m || !bins.len || !refs.len || route.len<24 || bool(pages.len)!=bool(images.len) || pages.len%sizeof(Page) || ridx.len/8+1!=route.len/12 || font.len!=95*16 || demo.len!=4 || proj.len!=32)return false;
        if(vert.len%8 || edges.len%9 || bins.len%12 || refs.len%4 || ridx.len%8)return false;
        for(size_t i=0;i<bins.len;i+=12){
            size_t a=val<uint32_t>(bins.p+i+4),z=val<uint32_t>(bins.p+i+8);
            if(a>refs.len/4 || z>refs.len/4-a)return false;
        }
        // The small pilot graph coexists with the national railway. Preserve larger and flash-backed books.
        bool compact=n<=65536 && m<=65536 && !section("EDGE").p && !section("EIDS").p;
        if(compact && (!packIds(edges,9,n) || !packIds(refs,4,m)))return false;
        if(compact)adj16=(uint16_t*)ps_malloc(2*m*2);
        else adj=(uint32_t*)ps_malloc(2*m*4);
        offsets=(uint32_t*)ps_calloc(n+1,4);auto fill=(uint32_t*)ps_malloc(n*4);
        routeBits=(uint8_t*)ps_calloc((m+7)/8,1);
        if(!offsets || (!adj && !adj16) || !fill || !routeBits){free(fill);return false;}
        for(size_t i=0;i<ridx.len;i+=8){
            unsigned id=val<uint32_t>(ridx.p+i),pos=val<uint32_t>(ridx.p+i+4);
            if(id>=m || pos>=route.len/12-1){free(fill);return false;}routeBits[id/8]|=1<<(id%8);
        }
        for(size_t i=0;i<m;++i){auto e=edge(i);if(unsigned(e.a)>=n || unsigned(e.b)>=n){free(fill);return false;}++offsets[e.a+1];++offsets[e.b+1];}
        for(size_t i=1;i<=n;++i)offsets[i]+=offsets[i-1];
        memcpy(fill,offsets,n*4);
        for(size_t i=0;i<m;++i){auto e=edge(i);
            if(adj16){adj16[fill[e.a]++]=uint16_t(i);adj16[fill[e.b]++]=uint16_t(i);}
            else{adj[fill[e.a]++]=i;adj[fill[e.b]++]=i;}}
        free(fill);return true;
    }
    bool onRoute(int id) const{return routeBits[id/8]&(1<<(id%8));}
    field::V node(int i) const{auto p=vert.p+8*i;return {float(val<int32_t>(p)),float(val<int32_t>(p+4))};}
    field::Edge edge(int i) const{
        if(adj16){auto p=edges.p+5*i;return {int(val<uint16_t>(p)),int(val<uint16_t>(p+2)),p[4]};}
        auto p=edges.p+9*i;return {int(val<uint32_t>(p)),int(val<uint32_t>(p+4)),p[8]};
    }
    template<class F> void incident(int n,F f) const{for(auto j=offsets[n];j<offsets[n+1];++j)f(adj16?adj16[j]:adj[j]);}
    template<class F> void nearby(field::V p,float r,F f) const{
        for(int x=floorf((p.x-r)/512);x<=floorf((p.x+r)/512);++x)for(int y=floorf((p.y-r)/512);y<=floorf((p.y+r)/512);++y){
            int l=0,h=bins.len/12;while(l<h){int mid=(l+h)/2;auto q=bins.p+12*mid;
                int a=val<int16_t>(q),b=val<int16_t>(q+2);if(a<x || (a==x && b<y))l=mid+1;else h=mid;}
            if(l==int(bins.len/12))continue;
            auto q=bins.p+12*l;
            if(val<int16_t>(q)!=x || val<int16_t>(q+2)!=y)continue;
            unsigned start=val<uint32_t>(q+4),n=val<uint32_t>(q+8);
            for(unsigned j=start;j<start+n;++j)f(adj16?val<uint16_t>(refs.p+2*j):val<uint32_t>(refs.p+4*j));
        }
    }
    field::V project(double lon,double lat) const{return {float((lon-val<double>(proj.p))*val<double>(proj.p+16)),float((lat-val<double>(proj.p+8))*val<double>(proj.p+24))};}
    Page page(int i) const{return unsigned(i)<pages.len/sizeof(Page)?val<Page>(pages.p+sizeof(Page)*i):Page{};}
    bool load(int i,uint8_t* base) const{auto p=page(i);return p.len && p.off<=images.len && p.len<=images.len-p.off &&
        tinfl_decompress_mem_to_mem(base,field::Plane,images.p+p.off,p.len,TINFL_FLAG_PARSE_ZLIB_HEADER)==field::Plane;}
    Location locate(field::Pose pose,int lastDir,float radius=110) const {
        Location out{-1,lastDir};float best=radius*radius;
        auto tryEdge=[&](int id){int lo=0,hi=ridx.len/8;
            while(lo<hi){int m=(lo+hi)/2;if(val<uint32_t>(ridx.p+8*m)<unsigned(id))lo=m+1;else hi=m;}
            if(lo==int(ridx.len/8) || val<uint32_t>(ridx.p+8*lo)!=unsigned(id))return;
            auto at=route.p+12*val<uint32_t>(ridx.p+8*lo+4);field::V a{val<float>(at),val<float>(at+4)};
            field::V b{val<float>(at+12),val<float>(at+16)};auto delta=b-a;float len=field::norm(delta);if(len<.1f)return;
            auto u=delta*(1/len);float along=std::clamp(field::dot(pose.p-a,u),0.f,len);auto err=pose.p-a-u*along;
            float lateral2=field::dot(err,err),cost=lateral2+(pose.edge==id?-1.f:0.f);
            if(cost<best){best=cost;out.lateral2=lateral2;out.s=val<float>(at+8)+along;float dot=field::dot(pose.d,u);
                out.dir=pose.v>2 && fabsf(dot)>.55f?(dot<0?-1:1):lastDir;}
        };
        nearby(pose.p,radius,tryEdge);return out;
    }
    Location projectedLocation(field::Pose p,Location last) const{
        if(p.edge<0 || !onRoute(p.edge))return last;
        // Exact edge -> path segment; adjacent parallel track cannot move the camera to a different km.
        unsigned lo=0,hi=ridx.len/8;
        while(lo<hi){unsigned mid=(lo+hi)/2;if(val<uint32_t>(ridx.p+8*mid)<unsigned(p.edge))lo=mid+1;else hi=mid;}
        if(lo>=ridx.len/8 || val<uint32_t>(ridx.p+8*lo)!=unsigned(p.edge))return last;
        auto at=route.p+12*val<uint32_t>(ridx.p+8*lo+4);field::V a{val<float>(at),val<float>(at+4)};
        field::V d{val<float>(at+12)-a.x,val<float>(at+16)-a.y};float len=field::norm(d);if(len<.1f)return last;
        auto u=d*(1/len);return {val<float>(at+8)+std::clamp(field::dot(p.p-a,u),0.f,len),
            p.v>.8f?(field::dot(p.d,u)<0?-1:1):last.dir,0};
    }
    bool sources(uint8_t* frame){auto s=section("INFO");return s.p && tinfl_decompress_mem_to_mem(frame,field::Plane,s.p,s.len,TINFL_FLAG_PARSE_ZLIB_HEADER)==field::Plane;}
    int choose(field::Pose pose,Location loc,bool terrain=false) const {
        float best=1e9f;int result=0;float want=std::clamp(pose.v*30/325,1.6f,3.2f);
        for(unsigned i=1;i<pages.len/sizeof(Page);++i){auto p=page(i);if(p.dir!=loc.dir*(terrain?2:1))continue;
            auto a=p.pixel(pose.p);if(a.x<24 || a.x>516 || a.y<52 || a.y>MapRows-46)continue;
            float l=(a.x-270)/170,f=(a.y-(MapRows*.5f+(terrain?0:195)))/240;
            float ds=loc.s<0?0:fabsf(loc.s-p.s)/(terrain?6000:750);
            float z=terrain?0:log2f(p.scale/want);float cost=l*l+f*f+ds*ds+1.6f*z*z;
            if(cost<best){best=cost;result=i;}}
        return result;
    }
    float routeLength()const{return route.len>=24?val<float>(route.p+route.len-4):0;}
    Location band(const RailBand& b)const{return alongRail(route.len/12,[&](unsigned j){return val<float>(route.p+12*j+8);},
        [&](unsigned j){auto p=route.p+12*j;return field::V{val<float>(p),val<float>(p+4)};},b);}
    field::Pose routePose(float s,int dir,float speed,field::State state) const{
        int last=route.len/12-1;auto at=[&](int i){return route.p+12*i;};s=std::clamp(s,0.f,val<float>(at(last)+8));
        int l=0,h=last;while(h-l>1){int m=(h+l)/2;if(val<float>(at(m)+8)<=s)l=m;else h=m;}
        auto a=at(l),b=at(l+1);field::V p{val<float>(a),val<float>(a+4)},q{val<float>(b),val<float>(b+4)};
        auto d=(q-p)*(1/field::norm(q-p));return {p+d*(s-val<float>(a+8)),d*float(dir),speed,-1,state};
    }
    field::Pose replay(float seconds,Location& loc)const{
        float length=val<float>(route.p+route.len-4);float s=fmodf(val<float>(demo.p)+seconds*(120/3.6f),length);
        loc={s,1};return routePose(s,1,120/3.6f,field::Tracked);
    }
    void flag(uint8_t* fb,const char* text) const{portraitFlag(fb,font.p,text);}
    void clock(uint8_t* fb,const char* text,bool trip=false) const{portraitClock(fb,font.p,text,trip);}
    void height(uint8_t* fb,const char* text,bool trip=false) const{portraitCells(fb,font.p,HeightX,HeightCells,text,trip);}
    void status(uint8_t* fb,const char* text,bool trip=false) const{portraitStatus(fb,font.p,text,trip);}
};
}
