// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_keyboard.h"

namespace badge::card {
struct BoardPick {
    sd::Hit hit{};
    unsigned source=0,call=0;
    uint32_t observed=0;
    ridebook::Relation relation=ridebook::Relation::Here;
    ridebook::DelayBand delay{};
};

// Retain just the reachable part of today's local departure board. The
// destination keyboard and the departure filter then need no more SD reads.
class BoardDirectory:public StationKeys {
    using Relation=ridebook::Relation;
    struct Candidate {
        BoardPick pick;
        uint32_t dep,left;
        unsigned previous,first;
        char train[32];
    };
    struct Later {unsigned site;uint32_t arr;};
    struct Posting {unsigned source;sd::Hit hit;};
    static constexpr unsigned Posts=2048,Capacity=1024,Calls=32768;
    MapBuf<Candidate> list;
    MapBuf<Later> onward;
    unsigned count=0,used=0;
    bool append(RideLookup& lookup,Posting p,uint32_t now,Relation relation,unsigned button){
        return lookup.journey(p.source,p.hit,[&](sd::StationCard& card,sd::Run run,int64_t zero){
            bool here=relation==Relation::Here,next=relation==Relation::Next;
            unsigned board=p.hit.seq;
            sd::Call origin;
            if(!card.call(lookup,run,board,origin))return false;
            if(origin.flags>=16 || origin.flags==5)return true;
            if(next){
                do{
                    if(!board)return true;
                    if(!card.call(lookup,run,--board,origin))return false;
                }while((origin.flags&15)==5);
                if(origin.flags>=16)return true;
            }
            uint32_t left=zero+origin.dep;
            unsigned begin=used;
            ridebook::DelayBand window;
            for(unsigned j=board+1;j<run.count;++j){
                sd::Call c;
                if(!card.call(lookup,run,j,c))return false;
                if((c.flags&15)==5)continue;
                if(begin==used){
                    if(c.flags>=16)return true;
                    window=boarding::boardingWindow(button,now,here,left,here?left:zero+c.arr);
                    if(!window.valid())return true;
                }
                if(c.flags>=16)continue;
                unsigned id=site(p.source,c.site);
                if(id==None || used>=Calls || count>=Capacity)return false;
                onward.get()[used++]={id,uint32_t(zero+c.arr)};
            }
            if(begin==used)return true;
            char label[96];
            if(!card.word(lookup,origin.word,label))return false;
            auto& e=list.get()[count++];
            e.dep=now-p.hit.delta;e.left=left;e.previous=site(p.source,origin.site);e.first=begin;
            if(e.previous==None)return false;
            e.pick={p.hit,p.source,p.hit.seq-board,now,relation,window};
            e.pick.hit.seq=uint16_t(board);e.pick.hit.delta=window.quantile(.5f);
            RideLookup::label(label,e.train);
            for(unsigned j=begin;j<used;++j)add(onward.get()[j].site);
            return true;
        });
    }
public:
    struct Row {
        BoardPick pick;
        unsigned previous,origin,to,score;
        uint32_t dep,arr,departureClock,arrivalClock,left;
        char train[32];
    };
    static constexpr unsigned Limit=30;
    Row rows[Limit]{};
    unsigned n=0;
    bool complete=false;
    unsigned departures()const{return count;}
    void close(){
        static_cast<StationKeys&>(*this)={};list.reset();onward.reset();
        n=count=used=0;complete=false;
    }
    static uint32_t arrival(const Row& r){return r.arrivalClock;}
    bool scan(RideLookup& lookup,RideFiles files,unsigned from,uint32_t now,Relation relation,unsigned button){
        count=n=used=0;complete=false;clearReach();
        auto band=ridebook::DelayBand::choose(button);
        if(!boundTo(files) || from>=size() || now<14400 || !band.valid() || !lookup.begin(files))return false;
        if(!list)list.reset((Candidate*)ps_malloc(Capacity*sizeof(Candidate)));
        if(!onward)onward.reset((Later*)ps_malloc(Calls*sizeof(Later)));
        MapBuf<Posting> buffer((Posting*)ps_malloc(Posts*sizeof(Posting)));
        if(!list || !onward || !buffer)return false;
        auto found=buffer.get();unsigned m=0;
        sd::Observation o{lat(from),lon(from),now,relation==Relation::Next?sd::Event::Arrival:sd::Event::Departure};
        unsigned early=relation==Relation::Previous?0:7200;
        unsigned late=relation==Relation::Previous?14400:unsigned(band.hi);
        if(!lookup.visits(o,early,late,[&](unsigned source,sd::Hit h){
            if(m>=Posts)return false;
            found[m++]={source,h};return true;
        }))return false;
        std::sort(found,found+m,[](const Posting& a,const Posting& b){
            return a.source!=b.source?a.source<b.source:sd::before(a.hit.key,b.hit.key);
        });
        for(unsigned j=0;j<m;++j)if(!append(lookup,found[j],now,relation,button))return false;
        aliases();complete=true;return true;
    }
    void filter(unsigned end,const WorldZones& zones){
        n=0;if(!complete)return;
        for(unsigned i=0;i<count;++i){
            auto& e=list.get()[i];
            unsigned stop=i+1<count?list.get()[i+1].first:used;
            unsigned j=e.first;
            if(end==None)j=stop-1;
            else while(j<stop && !near(onward.get()[j].site,end))++j;
            if(j==stop)continue;
            auto dest=onward.get()[j];
            unsigned score=std::abs(int(e.pick.observed-e.dep)-e.pick.hit.delta);
            unsigned k=0;
            for(;k<n;++k){
                auto& b=rows[k];
                if(e.dep==b.dep && dest.arr==b.arr && !strcmp(e.train,b.train) && near(dest.site,b.to)){k=Limit;break;}
                if(score<b.score || (score==b.score && e.dep<b.dep))break;
            }
            if(k==Limit)continue;
            if(n<Limit)++n;
            for(unsigned m=n-1;m>k;--m)rows[m]=rows[m-1];
            auto& b=rows[k];b.pick=e.pick;b.previous=e.previous;b.to=dest.site;b.score=score;
            b.origin=e.pick.relation==Relation::Next?onward.get()[e.first].site:e.previous;
            b.dep=e.dep;b.arr=dest.arr;b.left=e.left;
            memcpy(b.train,e.train,sizeof(b.train));
        }
        for(unsigned i=0;i<n;++i){
            auto& r=rows[i];
            r.departureClock=local(r.origin,r.dep,zones);
            r.arrivalClock=local(r.to,r.arr,zones);
            r.left=local(r.previous,r.left,zones);
        }
    }
};
}
