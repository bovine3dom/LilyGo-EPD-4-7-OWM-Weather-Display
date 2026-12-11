// SPDX-License-Identifier: GPL-3.0-only
// Host-side external sort and overview generation for a page-addressed railway map.
#include "rail_geometry.hpp"
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <queue>
#include <stdexcept>
#include <vector>
using namespace field::tiles;
namespace fs=std::filesystem;
namespace {
using Mask=std::array<uint8_t,128>;
struct Post {uint32_t key;std::array<uint8_t,24> data;};
static_assert(sizeof(Post)==28);
bool less(const Post& a,const Post& b){return a.key!=b.key?a.key<b.key:a.data<b.data;}
void put(uint8_t* b,uint64_t v,int n){for(int i=0;i<n;++i){b[i]=uint8_t(v);v>>=8;}}
uint64_t get(const uint8_t* b,int n){uint64_t x=0;while(n)x=(x<<8)|b[--n];return x;}
std::ofstream output(const fs::path& path){std::ofstream out(path,std::ios::binary);out.exceptions(std::ios::badbit|std::ios::failbit);return out;}
void word(std::ofstream& out,uint32_t v){uint8_t b[4];put(b,v,4);out.write(reinterpret_cast<char*>(b),4);}
bool read(std::ifstream& in,void* p,size_t n){if(in.read(static_cast<char*>(p),n))return true;if(!in.eof()||in.gcount())throw std::runtime_error("Incomplete spool row");return false;}
struct Sort {
    fs::path dir;size_t limit;unsigned serial=0;std::vector<Post> buf;std::vector<fs::path> runs;
    Sort(fs::path d,size_t l):dir(std::move(d)),limit(l){buf.reserve(l);}
    fs::path next(){return dir/("spill-"+std::to_string(++serial));}
    void flush(){if(buf.empty())return;std::sort(buf.begin(),buf.end(),less);auto p=next();auto out=output(p);
        out.write(reinterpret_cast<char*>(buf.data()),buf.size()*sizeof(Post));out.close();runs.push_back(p);buf.clear();}
    void add(Post p){buf.push_back(p);if(buf.size()==limit)flush();}
    template<class Emit> static void merge(const std::vector<fs::path>& paths,Emit emit){
        struct Row {Post p;unsigned f;};auto order=[](const Row& x,const Row& y){return less(y.p,x.p);};
        std::priority_queue<Row,std::vector<Row>,decltype(order)> q(order);std::vector<std::ifstream> input;
        for(auto& path:paths){input.emplace_back(path,std::ios::binary);if(!input.back())throw std::runtime_error("Cannot reopen sort run");
            Post p;if(read(input.back(),&p,sizeof p))q.push({p,unsigned(input.size()-1)});}
        while(!q.empty()){auto r=q.top();q.pop();emit(r.p);if(read(input[r.f],&r.p,sizeof r.p))q.push(r);}
    }
    template<class Emit> void finish(Emit emit){flush();while(runs.size()>32){std::vector<fs::path> group;
        for(size_t i=0;i<runs.size();i+=32){auto stop=std::min(i+32,runs.size());std::vector<fs::path> batch(runs.begin()+i,runs.begin()+stop);
            if(batch.size()==1){group.push_back(batch[0]);continue;}auto p=next();auto out=output(p);
            merge(batch,[&](const Post& r){out.write(reinterpret_cast<const char*>(&r),sizeof r);});out.close();group.push_back(p);
            for(const auto& old:batch)fs::remove(old);}
        runs=std::move(group);}
        merge(runs,emit);for(const auto& old:runs)fs::remove(old);
    }
};
Post pack(uint32_t id,Box t,const Edge& e){Post r{id,{}};auto p=r.data.data();put(p,e.a.id,5);put(p+5,e.b.id,5);
    int v[]={e.a.x-t.w,e.a.y-t.s,e.b.x-t.w,e.b.y-t.s};for(unsigned i=0;i<4;++i){
        if(v[i]<-8388608||v[i]>8388607)throw std::runtime_error("OSM segment exceeds local coordinate span");
        put(p+10+3*i,uint32_t(v[i]),3);}p[22]=e.flags;return r;
}
void set(Mask& m,int x,int y){m[y*4+x/8]|=uint8_t(1u<<(x&7));}
bool bit(const Mask& m,int x,int y){return (m[y*4+x/8]>>(x&7))&1;}
void paint(Mask& m,Box t,int ix,int iy,const Edge& e,Box crop){
    Box b{std::max(t.w,crop.w),std::max(t.s,crop.s),std::min(t.e,crop.e),std::min(t.n,crop.n)};Slice s;
    if(!cut(b,e,s))throw std::runtime_error("Invalid tile intersection");
    auto axis=[](int a,int b,double at,int origin,int half){return 16*half+std::clamp(int(std::floor((a+at*(b-a)-origin)/(Step/16))),0,15);};
    int x=axis(e.a.x,e.b.x,s.first,t.w,ix%2),y=axis(e.a.y,e.b.y,s.first,t.s,iy%2);
    int u=axis(e.a.x,e.b.x,s.last,t.w,ix%2),v=axis(e.a.y,e.b.y,s.last,t.s,iy%2);
    int dx=std::abs(u-x),sx=x<u?1:-1,dy=-std::abs(v-y),sy=y<v?1:-1,err=dx+dy;
    for(;;){set(m,x,y);if(x==u&&y==v)break;int twice=2*err;if(twice>=dy){err+=dy;x+=sx;}if(twice<=dx){err+=dx;y+=sy;}}
}
void build(const fs::path& src,const fs::path& tmp,Box crop,unsigned limit){
    Sort sort(tmp,limit);std::ifstream in(src,std::ios::binary);if(!in)throw std::runtime_error("Cannot open edge spool");
    uint8_t raw[33];uint64_t before=0,accepted=0,posts=0;while(read(in,raw,sizeof raw)){
        Edge e{{get(raw,8),int32_t(get(raw+16,4)),int32_t(get(raw+20,4))},{get(raw+8,8),int32_t(get(raw+24,4)),int32_t(get(raw+28,4))},raw[32]};++before;
        if(!e.a.id || e.a.id>=e.b.id || e.b.id>=1ull<<40 || (e.flags&7)>4 || (e.flags&192) ||
            std::abs(int64_t(e.a.x))>18000000 || std::abs(int64_t(e.b.x))>18000000 || std::abs(int64_t(e.a.y))>9000000 || std::abs(int64_t(e.b.y))>9000000)
            throw std::runtime_error("Invalid raw OSM pair");
        Slice s;if(!cut(crop,e,s))continue;++accepted;
        int x0=tx(std::max(crop.w,std::min(e.a.x,e.b.x))),x1=tx(std::min(crop.e,std::max(e.a.x,e.b.x)));
        int y0=ty(std::max(crop.s,std::min(e.a.y,e.b.y))),y1=ty(std::min(crop.n,std::max(e.a.y,e.b.y)));
        if(int64_t(x1-x0+1)*(y1-y0+1)>262144)throw std::runtime_error("Implausibly long OSM pair");
        for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x){Box b=tile(x,y);Box both{std::max(b.w,crop.w),std::max(b.s,crop.s),std::min(b.e,crop.e),std::min(b.n,crop.n)};
            if(cut(both,e,s)){sort.add(pack(key(x,y),b,e));++posts;}}
    }
    std::map<uint32_t,Mask> masks,parent;auto links=output(tmp/"links"),idx=output(tmp/"tiles"),overview=output(tmp/"masks");
    Post previous{};bool seen=false;uint64_t ne=0,nt=0;uint32_t first=0,maxTile=0,tiles[Levels]{};
    auto directory=[&](){if(!seen)return;word(idx,previous.key);word(idx,first);word(idx,uint32_t(ne)-first);maxTile=std::max(maxTile,uint32_t(ne)-first);++nt;};
    sort.finish([&](const Post& r){if(seen && r.key==previous.key && r.data==previous.data)return;
        if(!seen || r.key!=previous.key){directory();first=uint32_t(ne);}if(ne>=UINT32_MAX)throw std::runtime_error("Split this map region");
        links.write(reinterpret_cast<const char*>(r.data.data()),24);++ne;previous=r;seen=true;
        if((r.data[22]&7)<=1){int x=r.key%Cols,y=r.key/Cols;Box b=tile(x,y);Edge e{};if(!decode(r.data.data(),b,e))throw std::runtime_error("Invalid stored edge");
            paint(masks[key(x/2,y/2)],b,x,y,e,crop);}
    });directory();links.close();idx.close();
    for(unsigned lv=0;lv<Levels;++lv){tiles[lv]=masks.size();for(const auto& [k,m]:masks){int x=k%Cols,y=k/Cols;word(overview,maskKey(lv,x,y));
        overview.write(reinterpret_cast<const char*>(m.data()),m.size());if(lv+1<Levels){auto& big=parent[key(x/4,y/4)];
            for(int j=0;j<32;++j)for(int i=0;i<32;++i)if(bit(m,i,j))set(big,8*(x%4)+i/4,8*(y%4)+j/4);}}
        masks.clear();masks.swap(parent);}
    overview.close();std::cout<<"{\"source_pairs\":"<<before<<",\"intersecting_pairs\":"<<accepted<<",\"tile_postings_before_dedup\":"<<posts
        <<",\"detail_rows\":"<<ne<<",\"detail_tiles\":"<<nt<<",\"max_rows_per_tile\":"<<maxTile<<",\"sort_files\":"<<sort.serial
        <<",\"overview_tiles\":["<<tiles[0]<<","<<tiles[1]<<","<<tiles[2]<<","<<tiles[3]<<"]}\n";
}
}
int main(int argc,char** argv){try{if(argc!=8)throw std::runtime_error("rail_tile_encode EDGES SCRATCH W S E N SORT_ROWS");
    Box b{std::stoi(argv[3]),std::stoi(argv[4]),std::stoi(argv[5]),std::stoi(argv[6])};auto n=std::stoul(argv[7]);
    if(!valid(b)||b.w>=b.e||b.s>=b.n||!n||n>1000000)throw std::runtime_error("Choose a valid box and sort budget");
    build(argv[1],argv[2],b,n);return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
