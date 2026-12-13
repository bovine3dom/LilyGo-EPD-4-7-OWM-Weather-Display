// SPDX-License-Identifier: GPL-3.0-only
// Run via route_fill.py. Input: checked, unpacked RNS2/RGP1 tables on a little-endian host.
#include "rail_router.hpp"
#include <array>
#include <filesystem>
#include <iostream>
#include <map>
#include <tuple>

namespace {
using namespace ridebook::bake;
#pragma pack(push,1)
struct Platform {int32_t y,x;uint32_t site;};
struct Run {uint32_t vehicle,service,first;uint16_t at,n,mask,pad;};
struct Call {uint32_t site,arr,dep,word,flags;};
struct Section {uint32_t vehicle,service;uint16_t at,n;uint32_t pattern;};
struct Pattern {uint32_t shape,base,n;};
struct Mark {uint32_t cm,flags;};
struct Shape {uint32_t first,n,length;};
struct Vertex {int32_t y,x;uint32_t cm;};
struct Range {uint32_t first,n;};
struct Limit {uint32_t end;uint16_t kmh;uint8_t cover,reserved;};
#pragma pack(pop)
static_assert(sizeof(Run)==20 && sizeof(Call)==20 && sizeof(Section)==16);
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<typename T> bool read(std::istream& f,T& p){
    if(f.read(reinterpret_cast<char*>(&p),sizeof(p)))return true;
    check(f.eof() && !f.gcount(),"truncated table");return false;
}
template<typename T> std::vector<T> load(const char* path){
    std::ifstream f(path,std::ios::binary);std::vector<T> v;T t;
    while(read(f,t))v.push_back(t);
    return v;
}
template<typename T> struct Append {
    std::ofstream out;
    uint32_t count;
    explicit Append(const char* path):out(path,std::ios::binary|std::ios::app){
        auto len=std::filesystem::file_size(path);
        check(out && len%sizeof(T)==0 && len/sizeof(T)<None,"table size");
        count=len/sizeof(T);
        out.exceptions(std::ios::failbit|std::ios::badbit);
    }
    uint32_t put(const T& t){
        out.write(reinterpret_cast<const char*>(&t),sizeof(t));return count++;
    }
};

// Bound interpolation error at the original cumulative distance, including hairpins.
std::vector<Vertex> simplify(const std::vector<Point>& points,std::vector<uint32_t>& cm){
    std::vector<Vertex> result;
    cm.push_back(0);double sum=0;
    for(size_t i=1;i<points.size();++i){
        sum+=100*std::max(.1f,distance(points[i-1],points[i]));
        check(sum<None,"route length overflow");cm.push_back(uint32_t(std::round(sum)));
    }
    std::vector<unsigned> pending{unsigned(points.size()-1)};
    auto add=[&](unsigned i){result.push_back({points[i].y*10,points[i].x*10,cm[i]});};
    add(0);unsigned i=0;
    while(!pending.empty()){
        unsigned j=pending.back(),split=0;
        double worst=8*8;
        Point a=points[i],b=points[j];
        double xm=longitudeScale((a.y+b.y)/2);
        for(unsigned k=i+1;k<j;++k){
            double t=double(cm[k]-cm[i])/(cm[j]-cm[i]);
            double dx=(points[k].x-a.x-t*(b.x-a.x))*xm,dy=(points[k].y-a.y-t*(b.y-a.y))*1.1132;
            if(dx*dx+dy*dy>worst){worst=dx*dx+dy*dy;split=k;}
        }
        if(split)pending.push_back(split);
        else{add(j);i=j;pending.pop_back();}
    }
    return result;
}

struct Fill {
    Router graph;
    std::vector<Site> sites;
    std::vector<Pattern> oldPatterns=load<Pattern>("patterns");
    std::vector<Mark> oldMarks=load<Mark>("marks");
    Append<Section> sections{"sections"};
    Append<Pattern> patterns{"patterns"};
    Append<Mark> marks{"marks"};
    Append<Shape> shapes{"shapes"};
    Append<Vertex> vertices{"vertices"};
    Append<Range> ranges{"ranges"};
    Append<Limit> limits{"limits"};
    unsigned maxSpans=0,withTunnel=0,withSpeed=0;
    using Key=std::tuple<uint32_t,uint32_t,unsigned>;
    std::map<Key,uint32_t> slices;
    struct Option {
        uint32_t shape=None,cm=0;
        float freeSeconds=0;
        uint32_t arrival=None;
        // Allow minute rounding and uncertain or missing OSM speed tags.
        bool fits(unsigned seconds)const{
            return shape!=None && freeSeconds<=seconds*1.12f+45 && cm<=seconds*11000ull+30000;
        }
    };
    struct Result {Status status;Option main,other;bool restart=false;};
    std::map<std::pair<uint32_t,uint32_t>,uint32_t> pairs;
    unsigned alternatives=0,longRequests=0,distinct=0;
    Option add(const Path& path){
        std::vector<uint32_t> cm;
        auto line=simplify(path.points,cm);
        if(line.size()>4097)return {};
        uint32_t len=line.back().cm;
        auto id=shapes.put({vertices.count,uint32_t(line.size()),len});
        for(auto v:line)vertices.put(v);
        // Keep exact speed and portal boundaries before chord simplification.
        // Store only posted limits. The router's defaults are search costs.
        check(cm.size()==path.track.size()+1,"missing edge attributes");
        unsigned first=limits.count;bool bore=false,posted=false;
        for(unsigned i=0;i<path.track.size();++i){
            auto a=path.track[i];
            bore|=a.cover==2;posted|=a.limit!=0;
            if(i+1<path.track.size() && a.cover==path.track[i+1].cover && a.limit==path.track[i+1].limit)continue;
            limits.put({cm[i+1],a.limit,a.cover,0});
        }
        ranges.put({first,limits.count-first});maxSpans=std::max(maxSpans,limits.count-first);
        withTunnel+=bore;withSpeed+=posted;
        return {id,len,path.freeSeconds,path.lastArc};
    }
    Option alternate(const Site& start,const Site& end,unsigned pace,const Path& primary,
                     Arrival from,bool continuing){
        if(primary.length<50000)return {};
        ++longRequests;
        Corridor corridor(primary);
        Path other;
        // Penalise the entire corridor. Also try pure distance when the speed cost
        // selects the same corridor twice. The budget limits each A* search.
        auto usable=[&](){
            return other.length<=1.35f*primary.length && primary.length<=1.35f*other.length &&
                   corridor.distinct(other);
        };
        // Both variants must support the same next leg on the card.
        uint32_t finish=continuing?primary.lastArc:None;
        if((graph.route(start,end,pace,other,&corridor,from,nullptr,false,finish)==Status::Routed && usable()) ||
           (graph.route(start,end,0,other,nullptr,from,nullptr,false,finish)==Status::Routed && usable())){
            ++distinct;return add(other);
        }
        return {};
    }
    // A-B can use different tracks for A-B-C and A-B-D. Share the
    // backwards search from C across trains and all their approaches to B.
    using Request=std::tuple<Key,uint32_t,bool,uint32_t,unsigned,bool>;
    std::map<Request,Result> cache;
    std::map<Key,Router::Exits> exits;
    std::map<Key,float> independent;
    unsigned waypoints=0,joined=0,restarts=0,detourCuts=0;
    std::array<unsigned,unsigned(Status::Count)> counts{};
    unsigned source=0,implausible=0,tooLong=0;
    std::ofstream audit{"routes.tsv"};
    explicit Fill(unsigned siteCount):sites(siteCount){
        audit.exceptions(std::ios::failbit|std::ios::badbit);
        audit<<"from\tto\tpace\tstatus\tshape\tmetres\tfast\ttunnel\tfirst_m\tlast_m\tvertices\tfree_s\tother_shape\tother_m\tother_free_s\n";
        for(auto p:load<Platform>("platforms"))sites.at(p.site).platforms.push_back({p.x,p.y});
    }
    unsigned speedClass(const Call& a,const Call& b)const{
        if(b.arr<=a.dep || a.site==b.site)return 0;
        float speed=distance(sites.at(a.site).centre,sites.at(b.site).centre)*3.6f/(b.arr-a.dep);
        return speed<75?90:speed<105?130:speed<140?170:speed<180?220:280;
    }
    uint32_t replacement(const std::vector<Call>& trip,unsigned i,Arrival& arrival){
        auto& a=trip.at(i);auto& b=trip.at(i+1);
        auto& start=sites.at(a.site);auto& end=sites.at(b.site);
        Arrival from=arrival;arrival={};
        unsigned pace=speedClass(a,b);
        if(!pace){++implausible;return None;}
        unsigned seconds=b.arr-a.dep;
        bool stop=b.flags<16 && b.flags!=5;
        unsigned onward=i+2<trip.size()?speedClass(b,trip[i+2]):0;
        uint32_t to=onward?trip[i+2].site:None;
        auto [it,inserted]=cache.try_emplace({{a.site,b.site,pace},from.arc,from.stop,to,onward,stop});
        auto& result=it->second;
        if(inserted){
            Path path;
            const Router::Exits* next=nullptr;
            if(onward){
                auto [tail,fresh]=exits.try_emplace({b.site,to,onward});
                if(fresh && graph.onward(end,sites.at(to),onward,tail->second)!=Status::Routed)
                    tail->second.clear();
                if(!tail->second.empty())next=&tail->second;
            }
            // Joining station tracks can change both snaps by up to
            // the platform radius. A longer diversion just to force
            // continuity is weaker evidence than a break in the graph.
            auto attempt=[&](const Router::Exits* onward){
                auto status=graph.route(start,end,pace,path,nullptr,from,onward,stop);
                if(status!=Status::Routed || (!onward && from.arc==None))return status;
                auto [base,fresh]=independent.try_emplace({a.site,b.site,pace},INFINITY);
                if(fresh){
                    Path plain;
                    if(graph.route(start,end,pace,plain)==Status::Routed)base->second=plain.length;
                }
                if(path.length>base->second+2*Router::Radius){++detourCuts;return Status::Detour;}
                return status;
            };
            auto plan=[&](){
                if(next && attempt(next)==Status::Routed){++waypoints;return Status::Routed;}
                // A missing connection beyond the stop still permits arrival.
                return attempt(nullptr);
            };
            result.status=plan();
            if(result.status!=Status::Routed && from.arc!=None){
                // Keep independently routable legs. The reader starts a
                // fresh window here instead of jumping to a different rail.
                result.restart=true;from={};result.status=plan();
            }
            unsigned before=vertices.count;
            if(result.status==Status::Routed){
                result.main=add(path);
                if(result.main.shape==None){++tooLong;result.status=Status::Budget;}
            }
            unsigned n=vertices.count-before;
            if(result.status==Status::Routed)result.other=alternate(start,end,pace,path,from,onward!=0);
            audit<<a.site<<'\t'<<b.site<<'\t'<<pace<<'\t'<<unsigned(result.status)<<'\t'<<result.main.shape<<'\t'
                 <<path.length<<'\t'<<path.fast<<'\t'<<path.tunnel<<'\t'<<path.firstError<<'\t'<<path.lastError<<'\t'<<n
                 <<'\t'<<result.main.freeSeconds<<'\t'<<result.other.shape<<'\t'<<result.other.cm*.01<<'\t'<<result.other.freeSeconds<<'\n';
            if(cache.size()%10000==0)std::cerr<<cache.size()<<" distinct routing requests\n";
        }
        if(result.status!=Status::Routed){++counts[unsigned(result.status)];return None;}
        // Calls in the same speed class can have different scheduled running times.
        // Apply the clock test for each service, outside the geometric cache.
        auto primary=result.main;
        uint32_t second=0;
        if(result.other.fits(seconds)){
            if(primary.fits(seconds)){second=result.other.shape+1;++alternatives;}
            else primary=result.other;
        }
        if(primary.cm>seconds*11000ull+30000){++implausible;return None;}
        ++counts[0];
        if(result.restart){second|=0x80000000u;++restarts;}
        else if(from.arc!=None)++joined;
        arrival={primary.arrival,stop};
        auto [p,fresh]=pairs.try_emplace({primary.shape,second});
        if(fresh){
            p->second=patterns.put({primary.shape,marks.count,2});
            // Only a two-call inferred shape has a spare terminal word.
            marks.put({0,0});marks.put({primary.cm,second});
        }
        return p->second;
    }
    void run(std::istream& edges,std::istream& speeds,unsigned pairs){
        graph.load(edges,speeds,pairs);
        for(auto& site:sites)graph.prepare(site);
        std::cerr<<"Rail graph ready: "<<sites.size()<<" sites\n";
        std::ifstream runs("runs",std::ios::binary),calls("calls",std::ios::binary),old("original",std::ios::binary);
        Run r;Section s{};bool has=read(old,s);unsigned at=0;
        std::vector<Call> trip;
        while(read(runs,r)){
            check(r.first==at && r.n>=2 && unsigned(r.at)+r.n<=65536,"run bounds");
            trip.resize(r.n);at+=r.n;
            for(auto& c:trip)check(read(calls,c),"short call list");
            unsigned last=unsigned(r.at)+r.n-1;
            Arrival arrival;
            for(unsigned k=r.at;k<last;){
                auto emit=[&](unsigned j,unsigned n,uint32_t pid){
                    if(pid!=None)sections.put({r.vehicle,r.service,uint16_t(j),uint16_t(n),pid});
                };
                if(!has || s.vehicle!=r.vehicle || s.at!=k){
                    emit(k,2,replacement(trip,k-r.at,arrival));++k;continue;
                }
                check(s.n>=2 && s.service==r.service && k+s.n<=last+1,"section/run mismatch");
                auto p=oldPatterns.at(s.pattern);
                check(p.n==s.n && uint64_t(p.base)+p.n<=oldMarks.size(),"pattern bounds");
                unsigned start=0;
                auto keep=[&](unsigned end){
                    if(end==start)return;
                    uint32_t pid=s.pattern;
                    if(start || end+1!=p.n){
                        auto [it,added]=slices.try_emplace({s.pattern,start,end});
                        if(added)it->second=patterns.put({p.shape,p.base+start,end-start+1});
                        pid=it->second;
                    }
                    emit(k+start,end-start+1,pid);
                };
                for(unsigned j=0;j+1<p.n;++j){
                    if(!oldMarks.at(p.base+j).flags){++source;arrival={};continue;}
                    auto pid=replacement(trip,k+j-r.at,arrival);
                    if(pid==None)continue; // Retain original quality flags where routing fails.
                    keep(j);emit(k+j,2,pid);start=j+1;
                }
                keep(p.n-1);k+=p.n-1;has=read(old,s);
            }
        }
        check(!has && calls.peek()==EOF,"trailing section or call");
        std::cout<<"{\"qualified_source\":"<<source<<",\"requests\":"<<cache.size()<<",\"routed\":"<<counts[0]
                 <<",\"waypoint_requests\":"<<waypoints<<",\"joined_legs\":"<<joined<<",\"window_breaks\":"<<restarts
                 <<",\"detour_cuts\":"<<detourCuts<<",\"no_snap\":"<<counts[1]<<",\"disconnected\":"<<counts[2]<<",\"no_path\":"<<counts[3]
                 <<",\"detour\":"<<counts[4]<<",\"budget\":"<<counts[5]<<",\"too_long_requests\":"<<tooLong
                 <<",\"implausible\":"<<implausible<<",\"long_requests\":"<<longRequests
                 <<",\"max_spans\":"<<maxSpans<<",\"with_tunnel\":"<<withTunnel<<",\"with_speed\":"<<withSpeed
                 <<",\"routed_shapes\":"<<ranges.count<<",\"spans\":"<<limits.count
                 <<",\"distinct_requests\":"<<distinct<<",\"paired_legs\":"<<alternatives<<",\"sections\":"<<sections.count<<",\"vertices\":"<<vertices.count<<"}\n";
    }
};
}
int main(int argc,char** argv){
    try{
        check(argc==5,"Run route_fill.py in a new scratch directory");
        std::ifstream edges(argv[1],std::ios::binary),speeds(argv[2],std::ios::binary);
        speeds.seekg(36);Fill bake(std::stoul(argv[3]));bake.run(edges,speeds,std::stoul(argv[4]));
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
