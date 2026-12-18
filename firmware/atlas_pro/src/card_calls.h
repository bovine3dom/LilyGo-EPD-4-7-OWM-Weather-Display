// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "badge_clock.h"
#include "card_journey.h"

namespace badge::card {
// Page the public calls by sequence. A station name or site can occur several
// times. Keep the train and file edition fixed until the rider taps Now.
class CallSheet {
    static constexpr unsigned Rows=7;
    struct Row {StopName name;ridebook::CallTimes plan;};
    Row rows[Rows];
    CardTrain train;
    char edition[65]{};
    MapBuf<uint16_t> seq;
    unsigned n=0,first=0;
    bool ok=false;
    bool current(const CardJourney& j)const{
        return j.hasCalls() && !strcmp(edition,j.edition) && ridebook::sameRun(train.key(),j.choice.key());
    }
    static int zone(const WorldZones& zones,const StopName& s){
        return s.mapped()?zones.locate(s.lat*1e-5,s.lon*1e-5):-1;
    }
public:
    unsigned buttons()const{return 2u | unsigned(ok && first) | (ok && first+Rows<n?4u:0u);}
    unsigned count()const{return n;}
    unsigned offset()const{return first;}
    bool load(CardJourney& j,RideFiles files,uint32_t now,int move){
        ok=false;
        auto& read=j.search;
        if(!read.begin(files))return false;
        if(!move){
            if(!j.hasCalls())return false;
            train=j.choice;memcpy(edition,j.edition,sizeof(edition));
            auto table=read.timetable(train.source);
            seq.reset(static_cast<uint16_t*>(ps_malloc(sizeof(uint16_t)*train.run.count)));
            if(!table || !seq)return false;
            j.times.update(j.passage,now);
            unsigned focus=j.times.next<0?train.match.at.seq:j.times.first+j.times.next;
            n=first=0;
            for(unsigned k=0;k<train.run.count;++k){
                sd::Call c;if(!table->call(read,train.run,k,c))return false;
                if((c.flags&15)==5)continue;
                if(k<=focus)first=n;
                seq.get()[n++]=k;
            }
            if(!n)return false;
            first=first>=3?first-3:0;
        }else{
            if(!seq || !n || strcmp(edition,j.edition))return false;
            first=move>0?first+Rows-1:first>=Rows-1?first-(Rows-1):0;
        }
        first=std::min(first,n>Rows?n-Rows:0);
        for(unsigned i=0;i<Rows && first+i<n;++i){
            auto& row=rows[i];ridebook::DatedCall c;uint32_t site;
            int k=int(seq.get()[first+i])-train.match.at.seq;
            if(!read.readCall(train,k,row.name,c,site))return false;
            row.plan={first+i?c.arrival:0,first+i+1<n?c.departure:0};
        }
        return ok=true;
    }
    template<class Ink> void paint(Ink& c,CardJourney& j,const WorldZones& zones,uint32_t now)const{
        header(c,"Station calls");
        const char* labels[]={"Earlier","Now","Later"};
        for(unsigned i=0;i<3;++i)if(buttons()&(1u<<i)){
            auto r=callButton(i);outline(c,r);c.text(r.x+75-int(strlen(labels[i]))*6,r.y+24,24,labels[i]);
        }
        if(!ok){c.text(32,144,24,"Calls unavailable");return;}
        bool live=current(j);
        if(live)j.times.update(j.passage,now);
        auto& p=j.times;
        char line[64];std::snprintf(line,sizeof(line),"%.18s   %u-%u / %u",train.label,first+1,std::min(n,first+Rows),n);
        c.text(32,120,24,line);
        c.text(32,162,16,"STATION");c.text(306,162,16,"SCHEDULE");c.text(428,162,16,"JOURNEY");
        constexpr int y0=232,step=88;
        int last=std::min(n-first,Rows)-1;
        c.box(39,y0-(first?40:0),3,last*step+(first?40:0)+(first+last+1<n?40:0));
        for(int i=0;i<=last;++i){
            auto& r=rows[i];int y=y0+step*i;
            unsigned k=seq.get()[first+i];
            int z=zone(zones,r.name);
            auto offset=[&](uint32_t utc){return z<0?WorldZones::Unknown:zones.offset(z,utc);};
            int off=offset(r.name.utc);
            c.box(34,y-6,13,13);
            c.text(60,y-23,strlen(r.name.name)<=17?24:16,r.name.name,284);
            if(off==WorldZones::Unknown)c.text(60,y+9,16,"UTC");
            else{
                time_t stamp=r.name.utc+off*60;tm d{};
                if(gmtime_r(&stamp,&d)){
                    std::snprintf(line,sizeof(line),"%02d/%02d  UTC%c%02d:%02d",d.tm_mday,d.tm_mon+1,off<0?'-':'+',abs(off)/60,abs(off)%60);
                    c.text(60,y+9,16,line,284);
                }
            }
            auto actual=strcmp(edition,j.edition)?ridebook::CallTimes{}:j.measured(train.key(),k);
            auto est=live?p.at(k):ridebook::CallTimes{};
            auto time=[&](int dy,const char* symbol,uint32_t scheduled,uint32_t seen,uint32_t predicted){
                auto clock=[&](int right,uint32_t utc,bool estimate){
                    if(!utc){c.text(right-36,y+dy,24,"-");return;}
                    char s[6];int tz=offset(utc);GpsClock{true}.format(s,utc,tz==WorldZones::Unknown?0:tz);
                    if(estimate)c.text(right-72,y+dy,24,"~");
                    c.text(right-60,y+dy,24,s);
                };
                c.text(284,y+dy+4,16,symbol);clock(374,scheduled,false);
                clock(502,scheduled?(seen?seen:predicted):0,!seen && predicted);
            };
            time(-28,"A",r.plan.arrival,actual.arrival,est.arrival);
            time(4,"D",r.plan.departure,actual.departure,est.departure);
            if(live && p.next>=0 && p.first+p.next==k){
                int marker=y;
                if(!p.platform && p.previous>=0 && p.previous!=p.next){
                    auto q=j.passage.active().plan();float a=q.stop(p.previous).chain,b=q.stop(p.next).chain;
                    if(a!=b)marker-=lroundf(step*std::clamp((b-p.chain)/(b-a),0.f,1.f));
                }
                if(marker>=y0-34)for(int dx=0;dx<17;++dx)c.box(13+dx,marker-12+dx*3/4,1,25-dx*3/2);
            }
            if(i<last)c.box(58,y+43,448,1);
        }
        c.text(32,824,16,live?"A Arrival    D Departure    ~ Estimate":"Train changed. Tap Now for the current train.");
    }
};
}
