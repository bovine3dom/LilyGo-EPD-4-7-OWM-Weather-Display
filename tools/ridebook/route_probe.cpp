// SPDX-License-Identifier: GPL-3.0-only
// Replay a station reader identity and its call index against a local route file.
#include "route_card.hpp"
#include <charconv>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace ridebook::sd;
namespace {
struct File {
    std::ifstream file; uint64_t bytes;
    explicit File(const char* path):file(path,std::ios::binary|std::ios::ate){if(!file)throw std::runtime_error("Cannot open card object");bytes=uint64_t(file.tellg());}
    bool operator()(uint32_t pg,uint8_t* dst){file.clear();file.seekg(uint64_t(pg)*4096);return bool(file.read(reinterpret_cast<char*>(dst),4096));}
};
uint32_t num(std::string_view s,uint32_t max,int base=10){uint32_t n=0;auto r=std::from_chars(s.data(),s.data()+s.size(),n,base);
    if(r.ec!=std::errc{} || r.ptr!=s.data()+s.size() || n>max)throw std::runtime_error("Invalid argument");
    return n;
}
int32_t coord(std::string_view s,int limit){
    const bool neg=!s.empty() && s.front()=='-';auto a=int32_t(num(neg?s.substr(1):s,limit));return neg?-a:a;
}
const char* status(FixStatus s){switch(s){case FixStatus::Ok:return "ok";case FixStatus::NoMatch:return "no match";
    case FixStatus::Ambiguous:return "ambiguous";case FixStatus::AtWindowEdge:return "window edge";case FixStatus::TooWide:return "window too wide";default:return "invalid";}}
void digest(std::string s,uint8_t (&dst)[32]){if(s.size()!=64)throw std::runtime_error("Expected a SHA-256");for(unsigned i=0;i<32;++i)dst[i]=num(s.substr(2*i,2),255,16);}
const char* status(PathStatus s){switch(s){case PathStatus::Ok:return "ok";case PathStatus::Missing:return "missing shape or anchors";
    case PathStatus::Uncertain:return "uncertain path";case PathStatus::OutsideLeg:return "outside leg";default:return "card error";}}
}
int main(int argc,char** argv){
    try{
        if(argc<9)throw std::runtime_error("usage: route_probe STATIONS ROUTES EDITION STATION_SHA VEHICLE RUN_START CALL FRACTION_0_TO_10000 [...] [--fix LAT_E6 LON_E6 FROM_CM TO_CM RADIUS_M]...");
        File station(argv[1]),route(argv[2]);uint8_t ed[32],obj[32];digest(argv[3],ed);digest(argv[4],obj);
        uint32_t v=num(argv[5],UINT32_MAX),part=num(argv[6],65535),call=num(argv[7],65535);
        static StationCard card;static RouteCard curves;
        if(!card.open(station,station.bytes,ed)||!curves.open(route,route.bytes,ed,obj))throw std::runtime_error("Wrong edition, station hash, or invalid file header");
        uint32_t lo=0,hi=card.runCount();Run run{};
        while(lo<hi){auto mid=lo+(hi-lo)/2;if(!card.run(station,mid,run))throw std::runtime_error("Invalid station run");
            if(run.vehicle<v || (run.vehicle==v && run.section<part))lo=mid+1;else hi=mid;}
        if(lo==card.runCount()||!card.run(station,lo,run)||run.vehicle!=v||run.section!=part){std::cout<<"{\"status\":\"unknown dated run\"}\n";return 0;}
        CurveLeg leg;uint8_t flags;auto s=curves.leg(route,run,call,leg,flags);
        if(s==PathStatus::Invalid)throw std::runtime_error("Route pages failed validation");
        auto headerReads=curves.reads;
        CurveLeg other;
        if(leg.paired() && !curves.alternative(route,leg,other))throw std::runtime_error("Bad alternate route");
        std::cout<<"{\"status\":\""<<status(s)<<"\",\"flags\":"<<unsigned(flags)<<",\"inferred\":"<<(leg.inferred()?"true":"false")<<",\"service\":"<<run.service<<",\"run_calls\":"<<run.count<<",\"length_cm\":"<<leg.lengthCm()
                 <<",\"starts_window\":"<<(leg.startsWindow()?"true":"false")
                 <<",\"other_cm\":"<<other.lengthCm()<<",\"short_prior\":"<<curves.shorterPrior()
                 <<",\"header_and_leg_reads\":"<<headerReads<<",\"spans\":[";
        bool first=true;
        if(s==PathStatus::Ok && !curves.profile(route,leg,[&](uint32_t cm,unsigned kmh,unsigned cover){
            std::cout<<(first?"":",")<<"["<<cm<<","<<kmh<<","<<cover<<"]";first=false;
        }))throw std::runtime_error("Bad track limits");
        std::cout<<"],\"points\":[";
        int i=8;Call a{},b{};
        // A geometry diagnostic: label the sampled distance fraction in
        // service seconds. The badge uses RailFusion for train times.
        auto fraction=[&](uint32_t cm){
            if(b.arr<=a.dep)return std::string("null");
            uint32_t len=leg.lengthCm();
            return std::to_string(a.dep+(uint64_t(b.arr-a.dep)*cm+len/2)/len);
        };
        if(s==PathStatus::Ok){if(!card.call(station,run,call,a)||!card.call(station,run,call+1,b))throw std::runtime_error("Bad call page");
            for(;i<argc && std::string_view(argv[i])!="--fix";++i){uint32_t bp=num(argv[i],10000),cm=uint32_t((uint64_t(leg.lengthCm())*bp+5000)/10000);
                auto reads=curves.reads;CurvePosition p;if(curves.position(route,leg,cm,p)!=PathStatus::Ok)throw std::runtime_error("Bad curve vertex");
                std::cout<<(i>8?",":"")<<"{\"bp\":"<<bp<<",\"lat_e6\":"<<p.latE6<<",\"lon_e6\":"<<p.lonE6<<",\"reference_service_s\":"
                         <<fraction(cm)<<",\"page_reads\":"<<curves.reads-reads<<"}";
            }
        }
        std::cout<<"],\"fixes\":[";
        if(s==PathStatus::Ok){bool comma=false;
            for(;i<argc;i+=6){if(argc-i<6 || std::string_view(argv[i])!="--fix")throw std::runtime_error("Expected a complete --fix group");
                CurvePosition p{coord(argv[i+1],90000000),coord(argv[i+2],180000000)};LocatedFix fix;auto reads=curves.reads;
                auto state=curves.locateFix(route,leg,p,num(argv[i+3],UINT32_MAX),num(argv[i+4],UINT32_MAX),num(argv[i+5],750),fix);
                if(state==FixStatus::Invalid)throw std::runtime_error("Invalid fix window or route page");
                std::cout<<(comma?",":"")<<"{\"status\":\""<<status(state)<<"\",\"page_reads\":"<<curves.reads-reads;comma=true;
                if(state==FixStatus::Ok){
                    std::cout<<",\"progress_cm\":"<<fix.progressCm<<",\"lateral_m\":"<<fix.lateralMetres<<",\"reference_service_s\":"<<fraction(fix.progressCm);
                }
                std::cout<<"}";
            }
        }
        std::cout<<"]}\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
}
