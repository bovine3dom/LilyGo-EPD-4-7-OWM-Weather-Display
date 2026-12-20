// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_context.h"
#include "atlas_cache.h"
#include "motion_hours.h"
#include "../../../tools/field_atlas/tracker.hpp"
#include "../../../tools/ridebook/discovery_noise.hpp"

namespace badge::card {
// The grid proposes dated services. It supplies neither a position nor a
// station visit. Replay the measured fixes on the retained route as usual.
class MovingSearch {
    static constexpr int Step=4000;
    static constexpr unsigned Capacity=sd::StationSearch::Keys;
    RoutePages<4> data;
    enum Table {Grid,Pieces,Points,Posts};
    struct Point {int16_t x,y;uint32_t cm;};
    struct Arc {uint32_t first,count,post,n,length;};
    struct Event {uint32_t departure,arrival,run;uint16_t seq,mask;};
    static_assert(sizeof(Point)==8 && sizeof(Arc)==20 && sizeof(Event)==16);
    struct Candidate {sd::Match match;unsigned source;float radius,weight;};
    Candidate list[Capacity],published[Capacity];
    // The map points into the same bounded shortlist. Always compare the
    // feed, service day and run, including for entries in the same bucket.
    struct KeyIndex {
        static_assert(Capacity<=UINT16_MAX);
        uint16_t head[Capacity],next[Capacity];
        static unsigned bucket(unsigned source,sd::Key key){
            return (key.run*2654435761u+uint32_t(key.day)*31+source)%Capacity;
        }
        void clear(){std::fill_n(head,Capacity,Capacity);}
        void insert(const Candidate& c,unsigned i){
            auto& first=head[bucket(c.source,c.match.at.key)];
            next[i]=first;first=i;
        }
        void erase(const Candidate& c,unsigned i){
            auto link=&head[bucket(c.source,c.match.at.key)];
            while(*link<Capacity && *link!=i)link=&next[*link];
            if(*link==i)*link=next[i];
        }
        unsigned find(const Candidate* rows,unsigned n,unsigned source,sd::Key key)const{
#if defined(H752_SEARCH_BENCH) || defined(H752_READ_TRACE)
            if(!indexed){
                for(unsigned j=0;j<n;++j)if(rows[j].source==source && sd::same(rows[j].match.at.key,key))return j;
                return Capacity;
            }
#endif
            for(unsigned j=head[bucket(source,key)];j<n;j=next[j])
                if(rows[j].source==source && sd::same(rows[j].match.at.key,key))return j;
            return Capacity;
        }
    } current,history;
    float presence[Capacity];
    unsigned n=0,kept=0,worst=Capacity;
    uint32_t query=0,previous=0;
    float repeat=0;
    static int bin(int x){return x<0?-1-((-x-1)/Step):x/Step;}
    static constexpr float North=1.1132f;
    static float east(int lat){return North*cosf(lat*(3.14159265f/18000000.f));}
    static bool valid(const sd::ReceiverEpoch& p){
        return p.utc>0 && p.utc<=UINT32_MAX && p.lat>=-9000000 && p.lat<=9000000 &&
            p.lon>=-18000000 && p.lon<=18000000 && p.kmh>=12 && p.kmh<=450 &&
            p.sigmaM>=0 && std::isfinite(p.sigmaM);
    }
    static bool before(const Candidate& a,const Candidate& b){
        return sd::ranksBefore(a.match,b.match) ||
            (!sd::ranksBefore(b.match,a.match) && a.source<b.source);
    }
    static int32_t score(float weight){return int32_t(lroundf(-600*logf(std::max(1e-12f,weight))));}
    void offer(unsigned source,sd::Hit h,float radius,float quality,float support,RouteAudit* log){
        // Mix a new service with a continuation of the same dated run.
        // On the continuation, replace the timetable prior by the
        // predicted change in delay. Apply the current location only once.
        if(repeat>0){
            unsigned j=history.find(published,kept,source,h.key);
            if(j<kept){
                auto& old=published[j];
                support+=repeat*old.weight*timing.continuation(previous,old.match.at.delta,
                    old.radius,query,h.delta,radius,old.match.at.seq==h.seq);
            }
        }
        float weight=quality*support;
        Candidate c{{h,score(weight),false},source,radius,weight};
        // Alternate curves, loops and a cell boundary can name the same
        // run more than once. Keep the best explanation of this passage.
        unsigned j=current.find(list,n,source,h.key);
        if(j<n){
            if(before(c,list[j])){
                list[j]=c;
                if(j==worst)worst=Capacity;
            }
            return;
        }
        if(n<Capacity){current.insert(c,n);list[n++]=c;return;}
        // Keep the best distinct keys across every table. The worst
        // retained rank can only improve, so a dropped key can enter
        // again if another curve gives it a better likelihood.
        ++overflowOffers;
        if(worst==Capacity)worst=std::max_element(list,list+n,before)-list;
        bool replace=before(c,list[worst]);
        if(log){auto& dropped=replace?list[worst]:c;log->dropped(dropped.source,dropped.match);}
        if(replace){
            current.erase(list[worst],worst);current.insert(c,worst);
            list[worst]=c;worst=Capacity;
        }
    }
    using Prior=ridebook::SchedulePrior;
    // StationCard validates a service span below 14 days. Include the
    // adjacent civil dates for UTC offsets and overnight departures.
    struct Date {int32_t d,t;unsigned mask;};
    Date dates[17];
    unsigned days=0;
    int late=Prior::Late;
    void calendar(const sd::StationCard& card,int64_t utc){
        int32_t base=utc/86400;
        auto latest=card.maxServiceSeconds();
        days=0;
        for(int32_t d=base-int32_t(latest/86400)-2;d<=base+1;++d){
            unsigned day;if(!card.maskDay(d,day))continue;
            int64_t t=utc-card.dayZero(d);
            if(t>=-Prior::Early && t<=int64_t(latest)+late)
                dates[days++]={d,int32_t(t),day};
        }
    }
    bool visits(unsigned source,RideLookup& lookup,sd::StationCard& card,const Arc& arc,
                float fraction,float quality,const sd::ReceiverEpoch& fix,RouteAudit* log,const MotionHours& hours){
        // Read a departure list once, even when two service dates overlap.
        // Entries are sorted by departure. The oldest date has the latest clock.
        const uint8_t* next=nullptr;
        unsigned end=0;
        for(unsigned j=0;j<arc.n;){
            if(j==end){
                unsigned at=arc.post+j;
                end=j+std::min(arc.n-j,MotionHours::Events-at%MotionHours::Events);
                if(hours.skip(at)){j=end;continue;}
                next=data.block(Posts,at,end-j);if(!next)return false;
            }
            Event e;memcpy(&e,next,sizeof e);next+=sizeof e;++j;
            if(e.departure>=e.arrival ||
               e.arrival>card.maxServiceSeconds() || e.run>=card.runCount())return false;
            if(int(e.departure)>dates[0].t+Prior::Early)break;
            for(unsigned k=0;k<days;++k){
                auto [d,t,day]=dates[k];
                if(int(e.departure)>t+Prior::Early)break;
                if(int(e.arrival)<t-late)continue;
                auto span=e.arrival-e.departure;
                int delta=t-int(e.departure)-int(lroundf(span*fraction));
                float radius=timing.radius(span,fraction);
                float support=timing.likelihood(delta,radius);
                if(!(support>0))continue;
                bool yes;if(!card.scheduled(lookup,day,e.mask,yes))return false;
                if(yes){
                    float pace=discovery.speed(arc.length*.01f,span,fraction,t-int(e.departure),fix.kmh/3.6f,fix.sigmaM);
                    offer(source,{{e.run,d},delta,e.seq,card.basis(d)},radius,quality*pace,support,log);
                }
            }
        }
        return true;
    }
    bool scan(RideFiles f,unsigned source,RideLookup& lookup,field::V motion,
              const sd::ReceiverEpoch& fix,float concentration,RouteAudit* log){
        auto& ref=f.refs->motion[source];if(!ref.bytes)return true;
        constexpr unsigned widths[]={8,20,8,16};
        auto p=data.open(f,source,ref,"MVI1","MVP1",widths);
        if(!p || sd::le32(p+76)!=Step)return false;
        int xmin=val<int32_t>(p+132),ymin=val<int32_t>(p+136);
        int xmax=val<int32_t>(p+140),ymax=val<int32_t>(p+144);
        if(xmin< -5000 || xmax>5000 || ymin< -2500 || ymax>2500 || xmax<xmin || ymax<ymin)return false;
        unsigned columns=xmax-xmin+1;
        if(columns*(ymax-ymin+1)!=data.rows(Grid))return false;
        int x=bin(fix.lon),y=bin(fix.lat);
        if(x<xmin || x>xmax || y<ymin || y>ymax)return true;
        uint32_t rows[2];
        if(!data.copy(Grid,(y-ymin)*columns+x-xmin,1,rows) || rows[0]>data.rows(Pieces) ||
           rows[1]>data.rows(Pieces)-rows[0])return false;
        if(!rows[1])return true;
        auto card=lookup.timetable(source);if(!card)return false;
        if(!card->searchable(fix.utc))return true;
        calendar(*card,fix.utc);if(!days)return true;
        MotionHours hours(ref,data.rows(Posts));
        for(unsigned k=0;k<days;++k)hours.include(dates[k].t,Prior::Early,late,card->maxServiceSeconds());
        float scale=east(fix.lat);
        auto local=[&](Point a){return field::V{(x*Step+a.x-fix.lon)*scale,(y*Step+a.y-fix.lat)*North};};
        for(unsigned j=0;j<rows[1];++j){
            Arc a;
            if(!data.copy(Pieces,rows[0]+j,1,&a) || !a.length || a.count<2 || !a.n ||
               a.first>data.rows(Points) || a.count>data.rows(Points)-a.first ||
               a.post>data.rows(Posts) || a.n>data.rows(Posts)-a.post)return false;
            Point left;if(!data.copy(Points,a.first,1,&left))return false;
            float best=0,fraction=0;auto u=local(left);
            for(unsigned i=1;i<a.count;++i){
                Point right;
                if(!data.copy(Points,a.first+i,1,&right) || left.cm>=right.cm || right.cm>a.length)return false;
                auto v=local(right),ab=v-u;
                float squared=field::dot(ab,ab);
                if(squared>0){
                    float t=std::clamp(-field::dot(u,ab)/squared,0.f,1.f);
                    auto d=u+ab*t;float distance=field::dot(d,d);
                    if(distance<=10000+9*fix.sigmaM*fix.sigmaM){
                        float cosine=field::dot(ab,motion)/sqrtf(squared);
                        float score=directionLikelihood(cosine,concentration)/(1+distance/(400+fix.sigmaM*fix.sigmaM));
                        if(score>best){
                            best=score;fraction=(left.cm+t*(right.cm-left.cm))/a.length;
                        }
                    }
                }
                u=v;left=right;
            }
            if(best>0 && !visits(source,lookup,*card,a,fraction,best,fix,log,hours))return false;
        }
        return true;
    }
    void boarding(RideLookup& lookup,const sd::ReceiverEpoch& at,float odds){
        // One earlier fix can support many departures. Take the best match
        // per dated run, including duplicate station IDs and loops. A failed
        // read or an unmatched stop must leave the motion proposal intact.
        std::fill_n(presence,n,0.f);
        sd::Observation place{at.lat,at.lon,at.utc,sd::Event::Departure};
        unsigned early=std::min<int64_t>(21600,query-at.utc+Prior::Early);
        if(!lookup.visits(place,early,std::min(late,21600),[&](unsigned source,sd::Hit h){
            unsigned j=current.find(list,n,source,h.key);
            if(j<n && h.seq<=list[j].match.at.seq){
                float support=discovery.presence(list[j].match.at.delta-h.delta,list[j].radius);
                presence[j]=std::max(presence[j],support);
            }
            return true;
        }))return;
        for(unsigned j=0;j<n;++j){
            list[j].weight*=1+odds*presence[j];
            list[j].match.score=score(list[j].weight);
        }
    }
public:
#if defined(H752_SEARCH_BENCH) || defined(H752_READ_TRACE)
    inline static bool indexed=true;
    uint32_t fingerprint()const{
        uint32_t hash=2166136261u;
        auto add=[&](uint32_t x){hash=(hash^x)*16777619u;};
        auto number=[&](float x){uint32_t bits;memcpy(&bits,&x,4);add(bits);};
        for(unsigned j=0;j<n;++j){
            auto& c=list[j];auto& h=c.match.at;
            add(c.source);add(h.key.run);add(h.key.day);add(h.seq);add(unsigned(h.basis));
            add(h.delta);add(c.match.score);number(c.weight);number(c.radius);
        }
        return hash;
    }
#endif
    ridebook::DiscoveryNoise discovery;
    // Counts offers at capacity, including repeat visits to an evicted
    // key. Only the surviving distinct keys become search proposals.
    unsigned overflowOffers=0;
    bool scanned=false;
    void proposals(RouteAudit& log)const{
        for(unsigned i=0;i<n;++i)log.offer(list[i].source,list[i].match);
    }
    float boardingOdds(const sd::ReceiverEpoch& a,const sd::ReceiverEpoch& b)const{
        if(!a.utc || a.utc<=previous || a.utc>=b.utc)return 0;
        return discovery.platform(b.utc-a.utc,a.kmh/3.6f,a.sigmaM);
    }
    // The grid has directed arcs. Use a circular likelihood relative to
    // perfect agreement. Even the opposite direction keeps finite support.
    static float directionLikelihood(float cosine,float concentration){
        return expf(concentration*(std::clamp(cosine,-1.f,1.f)-1));
    }
    ridebook::PassageNoise timing;
    void reset(){previous=kept=n=0;}
    static bool directed(const sd::ReceiverEpoch& b){
        float magnitude=hypotf(b.courseEast,b.courseNorth);
        return valid(b) && std::isfinite(magnitude) && magnitude>0;
    }
    static bool usable(const sd::ReceiverEpoch& a,const sd::ReceiverEpoch& b){
        if(!valid(a) || !valid(b))return false;
        int64_t dt=b.utc-a.utc;
        if(dt<8 || dt>35 || std::abs(int64_t(b.ms-a.ms)-dt*1000)>2000)return false;
        float metres=hypotf((b.lon-a.lon)*east(b.lat),(b.lat-a.lat)*North);
        return metres>=std::max(120.f,4*(a.sigmaM+b.sigmaM)) && metres<=dt*125+100;
    }
    bool find(RideLookup& lookup,RideFiles f,const sd::ReceiverEpoch& b,
              const sd::ReceiverEpoch* prior,field::TrackNoise noise={},const sd::ReceiverEpoch* start=nullptr,
              RouteAudit* log=nullptr){
        scanned=false;overflowOffers=0;worst=Capacity;current.clear();
        n=0;if(!f.refs || !(prior?usable(*prior,b):directed(b)))return false;
        // A displacement and a reported bearing from the same interval
        // share errors. Use one direction, with the graph's speed response.
        field::V motion=prior?field::V{(b.lon-prior->lon)*east(b.lat),(b.lat-prior->lat)*North}
                             :field::V{b.courseEast,b.courseNorth};
        motion=motion*(1/field::norm(motion));
        float concentration=noise.bearing(b.kmh/3.6f);
        if(!prior)concentration*=noise.motion.alignment(b.uncertainty);
        // Publish the top keys only after a complete scan of all tables.
        query=b.utc;
        // A new draw gives each of the previous keys equal prior mass.
        // Compare the continuation with that draw, in the same units.
        repeat=previous && query>previous?kept*timing.repeatOdds(query-previous):0;
        late=timing.latest();
        unsigned budget=AtlasCache::PayloadBlocks;
        for(unsigned k=0;k<RideRefs::Tables;++k)if(f.refs->motion[k].bytes){
            data.limit=budget;
            if(!scan(f,k,lookup,motion,b,concentration,log)){
                if(log)proposals(*log);
                n=0;return false;
            }
            budget-=data.reads;
        }
        if(n && start){
            float odds=boardingOdds(*start,b);
            if(odds>0)boarding(lookup,*start,odds);
        }
        std::sort(list,list+n,before);scanned=true;
        if(log)proposals(*log);
        return n>0;
    }
    bool page(RideLookup& lookup,unsigned skip,TrainPage& result,bool fresh=false){
        auto rows=fresh?list:published;unsigned size=fresh?n:kept;
        if(skip>=size)return false;
        result={};result.table=rows[0].source;result.status=sd::Status::Ok;
        result.skipped=skip;result.total=size;
        for(unsigned i=skip;i<size && result.n<TrainPage::Limit;++i){
            auto& c=rows[i];auto& row=result.trains[result.n++];
            if(!lookup.board(c.source,c.match.at,row))return false;
            row.match=c.match;row.moving=true;
        }
        if(fresh){
            // Commit history together with the page. A failed transfer
            // or a request for more rows supplies no new measurement.
            previous=query;kept=n;std::copy_n(list,n,published);
            history.clear();
            float total=0;for(unsigned i=0;i<n;++i){history.insert(published[i],i);total+=published[i].weight;}
            if(total>0)for(unsigned i=0;i<n;++i)published[i].weight/=total;
        }
        return true;
    }
};
}
