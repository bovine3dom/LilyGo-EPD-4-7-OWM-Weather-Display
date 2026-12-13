// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "through_ride.h"
#include "../../../tools/ridebook/through_selection.hpp"
#include "../../../tools/ridebook/picker_ends.hpp"
namespace badge {
struct RailSight {uint32_t utc=0,tick=0;field::V xy{},course{};float kmh=NAN,sigma=0;uint32_t station=0;};
// Keep receiver observations in world coordinates. Chain metres belong to one table only.
struct JunctionLog {
    RailSight last,points[10];unsigned n=0;ridebook::Evidence calls;const ridebook::StationPlaces* places=nullptr;
    void stationEvents(const ridebook::Evidence& measured,const ridebook::StationPlaces& index){
        places=&index;for(unsigned i=0;i<measured.n;++i){auto e=measured.items[i];e.station=index.canonical(e.station);calls.add(e);}}
    const ridebook::Anchor* stop(const ridebook::Timetable& tt,uint32_t id)const{
        return ridebook::RideSession::tableAnchor(tt,places?places->canonical(id):id,places);}
    void add(RailSight s){
        if(!s.utc || !std::isfinite(s.sigma) || s.sigma<0 || s.sigma>60)return;
        if(last.utc && (s.utc<last.utc || std::abs(int64_t(s.utc)-last.utc-int64_t((s.tick-last.tick)/1000))>5)){n=0;calls={};}
        if(!n || s.utc>=points[n-1].utc+30){if(n==10){std::move(points+1,points+10,points);--n;}points[n++]=s;}
        last=s;
    }
    void split(uint32_t now){auto site=last;auto index=places;*this={};places=index;
        if(site.station && std::isfinite(site.kmh) && site.kmh<=7.2f && now-site.tick<=120000){site.course={};add(site);}}
    static float strip(float sigma){return std::clamp(70.f+3*sigma,90.f,180.f);}
    static Location locate(const FieldTrips& f,const Book& b,int line,const RailSight& s){
        float mps=std::isfinite(s.kmh)?s.kmh/3.6f:0,r=s.station?460.f:strip(s.sigma);
        if(line>=0)return f.on(line,s.xy,s.course,mps,0,r).loc;
        return b.locate({s.xy,s.course,mps,-1,field::Free},0,r);
    }
    struct Query {ridebook::Position p;ridebook::Evidence events;ridebook::Trail trail;bool native=false;};
    Query project(const FieldTrips& f,const Book& b,int line,const ridebook::Timetable& tt,const ridebook::RideSession& ride)const{
        Query q;auto a=locate(f,b,line,last);if(!last.utc || a.s<0 || !tt.covers(last.utc))return q;
        q.p={last.utc,a.s,std::isfinite(last.kmh) && last.kmh>7.2f?a.dir:0,0};
        if(last.station && a.lateral2>strip(last.sigma)*strip(last.sigma)){
            auto a=stop(tt,last.station);if(!a)return {};
            q.p={last.utc,a->chain,0,a->id};}
        unsigned first=n;
        for(unsigned j=n;j>0;--j){const auto& s=points[j-1];if(last.utc-s.utc>300 || locate(f,b,line,s).s<0)break;first=j-1;}
        for(unsigned j=first;j<n;++j){const auto& s=points[j];if(s.utc>=last.utc || !(s.kmh>12))continue;
            auto at=locate(f,b,line,s);if(at.dir && (!q.p.dir || at.dir==q.p.dir))q.trail.points[q.trail.n++]={s.utc,at.s,at.dir,0};}
        // Translate a measured physical place into this table's provider ID. A pass bit belongs to one table.
        for(auto history:{&calls,&ride.events})for(unsigned j=0;j<history->n;++j){auto e=history->items[j];if(e.utc>last.utc)continue;
            if(auto a=stop(tt,e.station)){e.station=a->id;q.events.add(e);}}
        return q;
    }
};
// Verify continuity in a scratch table before changing the run-key space.
// A fix near a junction can propose a new section; only the same dated
// service may carry a rider selection into it.
inline bool followSection(FieldTrips& fields,ridebook::Timetable& tt,ridebook::RideSession& ride,
                          const ridebook::StationPlaces& places,int line,ridebook::Position p,
                          const uint8_t* pilot,size_t plen){
    if(ride.fromCall())return through::advance(fields,tt,ride,nullptr,line,p);
    FieldTrips::Table candidate;
    if(!fields.inspect(line,candidate,pilot,plen))return false;
    ridebook::RunKey next;
    if(ride.selected.run>=0){
        if(through::edition(fields.active(),tt) && through::edition(line,candidate.tt)){
            next=through::observed(fields.active(),ride.selected,line,candidate.tt,p);
        }else{
            ridebook::ThroughSelection carried;carried.take(tt,ride.selected,places);
            next=carried.on(candidate.tt,p,places);
        }
        if(next.run<0)return false;
    }
    fields.use(line,std::move(candidate),tt);
    if(next.run>=0)ride.continueOn(next);
    else ride.changeLine();
    return true;
}
struct NamedTrain {int line=-2;ridebook::RunKey key;};
inline bool sameTrain(NamedTrain a,NamedTrain b){return a.line==b.line && ridebook::sameRun(a.key,b.key);}
struct ChoiceInk {const char* title;ridebook::PickerRoute route;};
class JunctionPicker {
public:
    struct Row {NamedTrain train;int rank;int16_t minutes;bool onward;char name[32];ridebook::PickerRoute route;};
private:
    std::unique_ptr<Row[]> rows;unsigned cap=0,n=0,start=0;uint32_t revision=0,stamp=0,obsUtc=0;NamedTrain actualPin;
    static bool equivalent(const Row& a,const Row& b){
        if(a.train.line==b.train.line)return sameTrain(a.train,b.train);
        auto x=a.route,y=b.route;
        return a.train.key.date==b.train.key.date && !strcmp(a.name,b.name) && x.from.whole && x.to.whole && y.from.whole && y.to.whole &&
            x.from.seconds==y.from.seconds && x.to.seconds==y.to.seconds && !strcmp(x.from.name,y.from.name) && !strcmp(x.to.name,y.to.name);
    }
    static bool before(const Row& a,const Row& b){
        if(a.rank!=b.rank)return a.rank<b.rank;
        int cmp=strcmp(a.name,b.name);if(cmp)return cmp<0;
        if(a.train.key.date!=b.train.key.date)return a.train.key.date<b.train.key.date;
        return a.train.line!=b.train.line?a.train.line<b.train.line:a.train.key.run<b.train.key.run;
    }
    void offer(const Row& row,int current){
        for(unsigned i=0;i<n;++i)if(equivalent(rows[i],row)){auto& old=rows[i];
            bool win=sameTrain(row.train,actualPin) || (!sameTrain(old.train,actualPin) && (row.onward!=old.onward?row.onward:
                row.rank!=old.rank?row.rank<old.rank:row.train.line==current));
            if(win)old=row;
            return;
        }
        if(cap==n){unsigned more=cap?cap*2:8;std::unique_ptr<Row[]> a(new(std::nothrow) Row[more]);if(!a){complete=false;return;}
            if(n)std::copy_n(rows.get(),n,a.get());
            rows=std::move(a);cap=more;}
        rows[n++]=row;
    }
    void page(){list={};list.total=n;list.skipped=start;
        for(unsigned j=start;j<std::min(n,start+ridebook::TrainList::Limit);++j){auto& r=rows[j];
            list.items[list.n++]={{int(j),r.train.key.date},0,r.rank,r.minutes};}
        list.service.candidates=n;
        if(pinned.run>=0)static_cast<ridebook::RunKey&>(list.service)=pinned;
        else list.service.guess=suggested;
    }
public:
    ridebook::TrainList list;ridebook::RunKey pinned,suggested;bool fresh=false,available=false,complete=true,typical=false;
    unsigned sections=0;int homeRank=INT32_MAX;
    const Row* row(unsigned j)const{return j<n?rows.get()+j:nullptr;}
    ChoiceInk ink(ridebook::RunKey k)const{auto p=row(k.run);return p?ChoiceInk{p->name,p->route}:ChoiceInk{"",{{"",0,false},{"",0,false}}};}
    unsigned offset()const{return 1+unsigned(pinned.run>=0);}
    static bool recent(const ridebook::RideSession& s,const JunctionLog& log,uint32_t now){return s.freshPosition(now).utc || (log.last.utc && now-log.last.tick<=ridebook::RideMeter::MaxGap);}
    bool due(const ridebook::RideSession& s,const JunctionLog& log,uint32_t now)const{return revision!=s.revision || fresh!=recent(s,log,now) ||
        !ridebook::sameRun(actualPin.key,s.selected) || (obsUtc!=log.last.utc && now-stamp>=12000);}
    static JunctionLog::Query query(const FieldTrips& f,const Book& b,const JunctionLog& log,int line,const ridebook::Timetable& tt,const ridebook::RideSession& s,uint32_t now){
        auto q=log.project(f,b,line,tt,s);if(line!=f.active())return q;
        auto p=s.pickerPosition(now);
        if(p.utc && (p.utc>log.last.utc || (q.p.utc && int64_t(p.utc)+12>=log.last.utc)))return {p,p.utc==q.p.utc?q.events:s.events,s.trail,true};
        return q;
    }
    // Scratch tables live for one scan. Row labels and endpoint names survive decompression buffer reuse.
    void update(const FieldTrips& f,const Book& b,const uint8_t* pilot,size_t plen,const ridebook::PickerEnds& ends,const JunctionLog& log,
                const ridebook::Timetable& active,const ridebook::RideSession& s,uint32_t now,unsigned& sheet,bool first=false){
        NamedTrain focus;unsigned i=sheet%list.rows(pinned.run>=0),base=offset();
        if(!first && i>=base && i<base+list.n){auto r=row(list.items[i-base].key.run);if(r)focus=r->train;}
        actualPin={f.active(),s.selected};n=sections=0;homeRank=INT32_MAX;complete=true;available=typical=false;revision=s.revision;
        fresh=recent(s,log,now);stamp=now;obsUtc=log.last.utc;int cur=f.active();
        bool manual=s.selected.run>=0;
        auto scan=[&](int line,const ridebook::Timetable& tt){
            auto q=manual?JunctionLog::Query{}:query(f,b,log,line,tt,s,now);
            if(!manual && !q.p.utc)return;
            available=true;typical|=tt.typical(q.p.utc);++sections;
            ridebook::TrainList::Item cursor;
            bool joint=manual || (q.native && s.coast.n && s.coast.epoch==q.p.utc);
            do{auto result=joint?s.choices(tt,now,cursor):tt.match(q.events,q.trail,q.p,q.native?s.service:ridebook::Service{},cursor);
                for(unsigned j=0;j<result.n;++j){auto item=result.items[j];auto plan=tt.plan(item.key);auto route=ends.route(tt,item.key,plan);
                    // Mapped fallback names refer to the open table. Regional names also live in the global directory.
                    auto stable=[&](ridebook::PickerEnd& end,unsigned k){auto id=plan.stop(k).id;if(line>=0 && end.name==tt.name(id)){
                        const char* text=f.station(id);end.name=text?text:"?";}};
                    stable(route.from,0);stable(route.to,plan.n-1);
                    Row r{{line,item.key},item.rank,item.minutes,std::fabs(plan.stop(plan.n-1).chain-q.p.chain)>315,{},route};
                    std::snprintf(r.name,sizeof(r.name),"%s",tt.label(item.key.run));if(line==cur)homeRank=std::min(homeRank,r.rank);offer(r,cur);
                }
                if(!result.more() || !result.n)break;
                cursor=result.items[result.n-1];
            }while(true);
        };
        scan(cur,active);
        for(int line=-1;!manual && log.last.utc && line<int(f.count());++line){if(line==cur || JunctionLog::locate(f,b,line,log.last).s<0)continue;
            FieldTrips::Table t;if(f.inspect(line,t,pilot,plen))scan(line,t.tt);else complete=false;}
        if(n)std::sort(rows.get(),rows.get()+n,before);
        pinned={manual?INT32_MAX:-1,0};suggested={};auto local=s.displayTrain();
        unsigned found=n;for(unsigned j=0;j<n;++j){auto x=rows[j].train;ridebook::RunKey k{int(j),x.key.date};
            if(sameTrain(x,actualPin))pinned=k;
            if(sameTrain(x,{cur,local}))suggested=k;
            if(sameTrain(x,focus))found=j;}
        if(s.selected.run<0 && !s.service.confirmed && complete && n && rows[0].rank<INT32_MAX && (n==1 || rows[0].rank<rows[1].rank))suggested={0,rows[0].train.key.date};
        if(first || start>=n)start=0;
        if(found<n){start=found/ridebook::TrainList::Limit*ridebook::TrainList::Limit;sheet=offset()+found-start;}
        else if(first || i>=base)sheet=0;
        page();
    }
    void focusSuggestion(unsigned& sheet){auto key=pinned.run>=0?pinned:suggested;if(unsigned(key.run)>=n)return;
        start=unsigned(key.run)/ridebook::TrainList::Limit*ridebook::TrainList::Limit;page();sheet=offset()+unsigned(key.run)-start;}
    template<class Select> bool select(unsigned& sheet,Select choose){unsigned i=sheet%list.rows(pinned.run>=0),base=offset();
        if(!i)return true;
        if(i<base)return choose(NamedTrain{actualPin.line,{}});
        if(i<base+list.n)return choose(rows[list.items[i-base].key.run].train);
        start=list.more()?start+list.n:0;page();sheet=0;return false;
    }
};
}
