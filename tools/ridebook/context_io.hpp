// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_router.hpp"
#include "route_rows.hpp"
#include <array>
#include <filesystem>
#include <fcntl.h>
#include <iostream>
#include <sys/mman.h>
#include <unistd.h>

namespace ridebook::context {
using namespace bake;
inline void check(bool valid,const char* s){if(!valid)throw std::runtime_error(s);}

template<class T> struct File {
    const uint8_t* mem=nullptr;
    const T* data=nullptr;
    size_t bytes=0,n=0;
    explicit File(const char* path,size_t skip=0):bytes(std::filesystem::file_size(path)){
        check(bytes>=skip && (bytes-skip)%sizeof(T)==0,"truncated input");
        n=(bytes-skip)/sizeof(T);
        if(!bytes)return;
        int fd=open(path,O_RDONLY);check(fd>=0,"opening input");
        mem=static_cast<uint8_t*>(mmap(nullptr,bytes,PROT_READ,MAP_PRIVATE,fd,0));close(fd);
        check(mem!=MAP_FAILED,"mapping input");
        data=reinterpret_cast<const T*>(mem+skip);
    }
    const T& operator[](size_t i)const{check(i<n,"table index");return data[i];}
    File(const File&)=delete;
    ~File(){if(mem)munmap(const_cast<uint8_t*>(mem),bytes);}
};
template<class T> struct Sink {
    std::ofstream out;
    uint32_t count=0;
    explicit Sink(const char* name):out(name,std::ios::binary){
        out.exceptions(std::ios::failbit|std::ios::badbit);
    }
    unsigned put(const T& t){
        check(count!=None,"output index overflow");
        out.write(reinterpret_cast<const char*>(&t),sizeof(t));return count++;
    }
};
struct Vec {
    double x,y;
    Vec operator+(Vec p)const{return {x+p.x,y+p.y};}
    Vec operator-(Vec p)const{return {x-p.x,y-p.y};}
    Vec operator*(double f)const{return {x*f,y*f};}
    double dot(Vec p)const{return x*p.x+y*p.y;}
    Vec normal()const{return {-y,x};}
    double square()const{return dot(*this);}
    double length()const{return std::sqrt(square());}
    Vec unit()const{double d=length();return d?*this*(1/d):Vec{};}
};
inline Vec chart(int x,int y){return {(x-9000000)*(.11132*.6807208689589178),(y-47100000)*.111132};}
inline Vec xy(const Vertex& v){return chart(v.x,v.y);}
inline Vec xy(Point v){return chart(v.x*10,v.y*10);}

struct Arc {
    const Vertex* v;
    unsigned n;
    Vec at(uint32_t s)const{
        auto b=std::lower_bound(v+1,v+n-1,s,[](const Vertex& q,uint32_t d){return q.cm<d;});
        auto a=b-1;check(a->cm<=s && s<=b->cm && a->cm<b->cm,"unordered shape");
        return xy(*a)+(xy(*b)-xy(*a))*(double(s-a->cm)/(b->cm-a->cm));
    }
};
struct Leg {uint32_t shape=None,lo=0,hi=0,alternative=None;};
struct Tables {
    File<Shape> shapes{"shapes"};
    File<Vertex> vertices{"vertices"};
    File<Run> runs{"runs"};
    File<Call> calls{"calls"};
    File<Section> sections{"sections"};
    File<Pattern> patterns{"patterns"};
    File<Mark> marks{"marks"};
    unsigned original,days,masks;
    Tables(){
        std::ifstream in("dimensions");
        check(bool(in>>original>>days>>masks) && original<=shapes.n && days<=2048 && masks<=65535,"input dimensions");
    }
    Arc arc(unsigned id)const{
        auto s=shapes[id];check(s.n>=2 && uint64_t(s.first)+s.n<=vertices.n,"shape bounds");
        return {vertices.data+s.first,s.n};
    }
    template<class Visit> void each(Visit visit)const{
        size_t k=0,at=0;
        std::vector<Leg> legs;
        for(unsigned j=0;j<runs.n;++j){
            auto r=runs[j];
            check(r.first==at && r.n>=2 && at+r.n<=calls.n && r.mask<masks,"run bounds");
            legs.assign(r.n-1,{});
            while(k<sections.n){
                auto s=sections[k];
                if(s.vehicle!=r.vehicle || s.at>=r.at+r.n-1)break;
                check(s.at>=r.at && s.service==r.service && s.at+s.n<=r.at+r.n,"section bounds");
                auto p=patterns[s.pattern];check(p.n==s.n && p.n>1,"section length");
                for(unsigned i=1;i<p.n;++i){
                    auto a=marks[p.base+i-1],b=marks[p.base+i];
                    auto& l=legs[s.at-r.at+i-1];
                    if(a.flags)continue; // Retained publisher gaps have no usable alignment.
                    check(l.shape==None && a.cm<b.cm && b.cm<=shapes[p.shape].length,"leg bounds");
                    l={p.shape,a.cm,b.cm};
                    if(p.shape>=original && (b.flags&0x7fffffffu)){
                        l.alternative=(b.flags&0x7fffffffu)-1;
                        check(p.n==2 && l.alternative>=original && l.alternative<shapes.n,"alternative shape");
                    }
                }
                ++k;
            }
            visit(r,legs);
            at+=r.n;
        }
        check(k==sections.n && at==calls.n,"trailing timetable rows");
    }
};

// A small geographic bin index shared by the graph and the surveyed axes.
class Grid {
    static constexpr int Side=200;
    std::unordered_map<uint64_t,std::vector<unsigned>> data;
    static uint64_t key(int x,int y){return (uint64_t(uint32_t(y))<<32)|uint32_t(x);}
    static int bin(double x){return int(std::floor(x/Side));}
public:
    void add(Vec a,Vec b,unsigned i){
        int x=bin(a.x),y=bin(a.y),u=bin(b.x),v=bin(b.y);
        check(std::abs(x-u)+std::abs(y-v)<2000,"oversize edge");
        for(int j=std::min(y,v);j<=std::max(y,v);++j)
            for(int k=std::min(x,u);k<=std::max(x,u);++k)data[key(k,j)].push_back(i);
    }
    template<class F> void near(Vec p,int r,F use)const{
        for(int j=bin(p.y-r);j<=bin(p.y+r);++j)
            for(int i=bin(p.x-r);i<=bin(p.x+r);++i){
                auto it=data.find(key(i,j));
                if(it!=data.end())for(auto id:it->second)use(id);
            }
    }
};
struct Attr {uint16_t ref,gauge;};
struct Board {
    File<Edge> e;
    File<Attr> tags{"attributes"};
    struct Node {unsigned start=None;uint32_t degree=0;};
    struct Dir {unsigned id,next;};
    std::vector<Node> nodes;
    std::vector<Dir> arcs;
    Grid grid;
    explicit Board(const char* edges):e(edges),arcs(2*e.n){
        check(e.n==tags.n,"OSM attribute count");
        std::unordered_map<uint64_t,uint32_t> ids;
        ids.reserve(e.n);
        for(unsigned i=0;i<e.n;++i){
            auto edge=e[i];if((edge.kind&7)>1)continue;
            grid.add(xy(edge.u),xy(edge.v),i);
            for(unsigned k=0;k<2;++k){
                auto [it,add]=ids.try_emplace(k?edge.b:edge.a,nodes.size());
                if(add)nodes.push_back({});
                auto& node=nodes[it->second];
                arcs[2*i+k]={it->second,node.start};node.start=2*i+k;++node.degree;
            }
        }
        std::cerr<<nodes.size()<<" OSM vertices\n";
    }
    Vec point(unsigned arc)const{auto a=e[arc/2];return xy(arc&1?a.v:a.u);}
    Vec delta(unsigned arc)const{return point(arc^1)-point(arc);}
    const Node& node(unsigned arc)const{return nodes[arcs[arc].id];}
};
}
