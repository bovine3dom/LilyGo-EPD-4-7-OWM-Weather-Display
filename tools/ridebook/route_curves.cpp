// SPDX-License-Identifier: GPL-3.0-only
// Host encoder. Approximate each curve at its original distance, including loops and reversals.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
using namespace std::literals;
constexpr unsigned Window = 129;
struct Pt { int32_t y, x; uint32_t cm; };
int32_t wrap(int32_t d) { return d>180000000 ? d-360000000 : d< -180000000 ? d+360000000 : d; }
template<class T> T number(std::string_view s) {
    T v{}; auto r=std::from_chars(s.data(),s.data()+s.size(),v);
    if(r.ec!=std::errc{} || r.ptr!=s.data()+s.size() || !std::isfinite(double(v)))
        throw std::runtime_error("Invalid source number");
    return v;
}
void put(std::ostream& out,uint32_t v) {
    char b[4]; for(unsigned i=0;i<4;++i)b[i]=static_cast<char>(v>>(8*i));out.write(b,4);
}
struct Encoder {
    std::ostream &index,&raw;
    double limit2;
    std::array<Pt,Window> p{};
    std::array<bool,Window> keep{};
    std::string id;
    unsigned n=0;
    uint64_t vertices=0,source=0,shapes=0,start=0,inShape=0,collapsed=0;
    double prevDist=-1;
    double maxAccepted=0;
    // 0.1117 m per microdegree bounds either coordinate axis on WGS84.
    void simplify(unsigned a,unsigned b) {
        double worst=0;unsigned cut=a;
        for(unsigned k=a+1;k<b;++k){
            double t=double(p[k].cm-p[a].cm)/(p[b].cm-p[a].cm);
            double dy=p[k].y-p[a].y-t*(p[b].y-p[a].y);
            double dx=wrap(p[k].x-p[a].x)-t*wrap(p[b].x-p[a].x);
            double sq=dx*dx+dy*dy;if(sq>worst){worst=sq;cut=k;}
        }
        if(worst>limit2){keep[cut]=true;simplify(a,cut);simplify(cut,b);}
        else maxAccepted=std::max(maxAccepted,worst);
    }
    void writePoint(const Pt& v,uint32_t gap){put(raw,uint32_t(v.y));put(raw,uint32_t(v.x));put(raw,v.cm);put(raw,gap);++vertices;}
    void flush() {
        if(n<2)return;
        keep.fill(false);keep[n-1]=true;simplify(0,n-1);
        uint32_t gap=0;
        for(unsigned i=1;i<n;++i){
            gap=std::max(gap,p[i].cm-p[i-1].cm);
            if(keep[i]){writePoint(p[i],gap);gap=0;}
        }
        p[0]=p[n-1];n=1;
    }
    void finish(){
        if(id.empty())return;
        flush();if(vertices-start<2 || vertices>UINT32_MAX)throw std::runtime_error("Shape exceeds catalogue bounds or has no measurable length: "+id);
        index<<id<<'\t'<<start<<'\t'<<vertices-start<<'\t'<<p[0].cm<<'\t'<<inShape<<'\n';++shapes;
    }
    void add(std::string_view key,double lat,double lon,uint32_t seq,double metres){
        if(key.empty() || key.find_first_of("\t\r\n")!=key.npos || std::abs(lat)>90 || std::abs(lon)>180 || metres<0 || metres>(UINT32_MAX-1)/100.)
            throw std::runtime_error("Shape exceeds coordinate or distance bounds");
        if(key!=id){finish();id=std::string(key);n=0;inShape=0;start=vertices;prevDist=-1;}
        if(seq!=inShape || metres<=prevDist || (!seq && metres!=0))throw std::runtime_error("Shape sequence or distance order: "+id);
        ++inShape;++source;prevDist=metres;
        Pt v{int32_t(std::llround(lat*1e6)),int32_t(std::llround(lon*1e6)),uint32_t(std::llround(metres*100))};
        if(n && v.cm==p[n-1].cm){
            if(std::abs(v.y-p[n-1].y)>1 || std::abs(wrap(v.x-p[n-1].x))>5)throw std::runtime_error("Position jump at one centimetre");
            ++collapsed;return;
        }
        if(!n)writePoint(v,0);
        p[n++]=v;if(n==Window)flush();
    }
};
}
int main(int argc,char** argv){
    try{
        if(argc!=5)throw std::runtime_error("route_curves SHAPES.txt INDEX.tsv POINTS.bin ERROR_M");
        double tol=number<double>(argv[4]);if(tol<1||tol>100)throw std::runtime_error("Choose 1 to 100 metres");
        std::ifstream in(argv[1]);std::ofstream index(argv[2]),out(argv[3],std::ios::binary);
        if(!in || !index || !out)throw std::runtime_error("Cannot open catalogue files");
        index.exceptions(std::ios::badbit|std::ios::failbit);out.exceptions(std::ios::badbit|std::ios::failbit);
        std::string line;std::getline(in,line);if(!line.empty()&&line.back()=='\r')line.pop_back();
        if(line!="shape_id,shape_pt_lat,shape_pt_lon,shape_pt_sequence,shape_dist_traveled")throw std::runtime_error("Expected a shaped Nigiri export");
        Encoder e{index,out,(tol/.1117)*(tol/.1117),{},{},{}};
        while(std::getline(in,line)){
            std::string_view v=line;if(!v.empty() && v.back()=='\r')v.remove_suffix(1);
            std::array<std::string_view,4> f;
            for(auto& col:f){auto i=v.find(',');if(i==v.npos)throw std::runtime_error("Short shape row");col=v.substr(0,i);v.remove_prefix(i+1);}
            e.add(f[0],number<double>(f[1]),number<double>(f[2]),number<uint32_t>(f[3]),number<double>(v));
        }
        if(in.bad())throw std::runtime_error("Short input read");
        e.finish();index.close();out.close();
        std::cout<<"{\"source_points\":"<<e.source<<",\"kept_points\":"<<e.vertices<<",\"shapes\":"<<e.shapes
                 <<",\"subcentimetre_points\":"<<e.collapsed<<",\"max_chord_error_m_at_quantized_source_vertices\":"
                 <<std::sqrt(e.maxAccepted)*.1117<<"}\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
