// SPDX-License-Identifier: GPL-3.0-only
// Opposing occupation in the reference calendar. Integrate the union on
// each day the train runs, including trains from other service days.
#include "context_io.hpp"
#include <map>
#include <numeric>

namespace {
using namespace ridebook::context;
constexpr int Day=86400,Hour=3600,Half=150;
struct Block {unsigned lo,hi;int id;};
struct Event {
    uint32_t leg;
    uint16_t mask;
    int start,end,day;
    bool operator<(const Event& e)const{return start<e.start;}
};
struct Load {uint8_t hour=0,bins[7]{};};
using List=std::vector<Event>;
struct Calendar {
    File<uint8_t> bits{"masks"};
    std::vector<std::vector<unsigned>> dates;
    unsigned stride;
    explicit Calendar(const Tables& t):dates(t.masks),stride((t.masks+7)/8){
        check(bits.n==stride*t.days,"calendar length");
        for(unsigned id=0;id<t.masks;++id)
            for(unsigned d=0;d<t.days;++d)if(runs(id,d))dates[id].push_back(d);
    }
    bool runs(unsigned id,int d)const{
        return d>=0 && unsigned(d)<bits.n/stride && (bits.data[stride*d+id/8]&(1<<(id%8)));
    }
};
struct Window {int begin,end,shift;unsigned mask;};
struct Conflict {
    const Calendar& days;
    const List& opposite;
    std::vector<Window> windows;
    Load score(const Event& e){
        windows.clear();
        // Bound each traversal by one hour. Sorted entry times also sort
        // the overlap intervals on the lag axis, including across midnight.
        for(int h=-1;h<=1;++h){
            Event from{0,0,e.start-Hour-Half-Day*h,0,0};
            auto j=std::lower_bound(opposite.begin(),opposite.end(),from);
            for(;j!=opposite.end();++j){
                int a=j->start+Day*h-e.end,b=j->end+Day*h-e.start;
                if(a>=Hour+Half)break;
                if(b> -Half)windows.push_back({std::max(-Half,a),std::min(Hour+Half,b),e.day+h-j->day,j->mask});
            }
        }
        auto& dates=days.dates.at(e.mask);
        if(windows.empty() || dates.empty())return {};
        std::array<unsigned,13> bins{};
        unsigned hour=0;
        for(int d:dates){
            int last=-Half;
            for(auto w:windows){
                int a=std::max(w.begin,last),b=w.end;
                if(a>=b || !days.runs(w.mask,d+w.shift))continue;
                last=b;hour+=std::max(0,std::min(b,Hour)-std::max(a,0));
                while(a<b){
                    int i=(a+Half)/(2*Half),end=std::min(b,(2*i+1)*Half);
                    bins[i]+=end-a;a=end;
                }
            }
        }
        Load result{};
        result.hour=std::lround(255.*hour/(Hour*dates.size()));
        unsigned peak=0;
        for(unsigned i=0;i<13;++i){
            unsigned v=std::lround(15.*bins[i]/(2*Half*dates.size()));
            peak=std::max(peak,v);result.bins[i/2]|=v<<(4*(i%2));
        }
        result.bins[6]|=peak<<4;
        return result;
    }
};
void bake(const Tables& t){
    File<Range> index("links");File<Block> blocks("blocks");
    Calendar dates(t);
    std::map<int,List> traffic;
    unsigned visits=0;
    t.each([&](Run r,const auto& legs){
        unsigned passenger=None;
        for(unsigned k=0;k<legs.size();++k){
            auto a=t.calls[r.first+k],b=t.calls[r.first+k+1];
            if(a.flags<16 && a.flags!=5)passenger=r.first+k;
            auto l=legs[k];
            if(passenger==None || l.shape==None || b.arr<=a.dep)continue;
            auto range=index[l.shape];
            for(unsigned i=0;i<range.n;++i){
                auto block=blocks[range.first+i];
                unsigned lo=std::max(l.lo,block.lo),hi=std::min(l.hi,block.hi);
                if(hi<lo+50000)continue;
                auto time=[&](unsigned x){return int(a.dep+std::lround(double(x-l.lo)*(b.arr-a.dep)/(l.hi-l.lo)));};
                int s=time(lo),e=time(hi),day=s/Day;
                if(e<=s || e-s>Hour)continue;
                traffic[block.id].push_back({passenger,r.mask,s-day*Day,e-day*Day,day});
                ++visits;
            }
        }
    });
    std::vector<Load> loads(t.calls.n);
    for(auto& row:traffic)std::sort(row.second.begin(),row.second.end());
    unsigned both=0;
    for(auto& [id,events]:traffic){
        auto it=traffic.find(-id);if(it==traffic.end())continue;
        ++both;Conflict conflict{dates,it->second,{}};
        for(auto& e:events){
            auto q=conflict.score(e);
            auto& at=loads[e.leg];
            // Use one physical block, even when the leg crosses many.
            if(q.hour>at.hour || (q.hour==at.hour && (q.bins[6]>>4)>(at.bins[6]>>4)))at=q;
        }
    }
    Sink<Load> out("traffic");
    unsigned exposed=0,busy=0;
    for(auto q:loads){exposed+=q.hour!=0;busy+=q.hour>=64;out.put(q);}
    std::cout<<"{\"visits\":"<<visits<<",\"opposing_blocks\":"<<both/2<<",\"nonzero\":"<<exposed
             <<",\"quarter_hour\":"<<busy<<"}\n";
}
}
int main(){
    try{bake(Tables{});}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
