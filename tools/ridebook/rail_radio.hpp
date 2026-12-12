// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "tunnel_forecast.hpp"
namespace ridebook {
// RF01: exact end chainages of contiguous mapped states, in travel-book line order.
class RailPortals {
    const uint8_t *offset=nullptr,*rows=nullptr;unsigned lines=0;
public:
    enum {Unknown=0,Open=1,Bore=2};
    struct Span{float lo,hi;unsigned kind;};
    unsigned count(int line)const{return unsigned(line)<lines?u16(offset+2*(line+1))-u16(offset+2*line):0;}
    Span span(int line,unsigned i)const{auto p=rows+5*(u16(offset+2*line)+i);float lo=0,hi;
        if(i)std::memcpy(&lo,p-5,4);
        std::memcpy(&hi,p,4);return {lo,hi,p[4]};}
    Span at(int line,float chain)const{
        unsigned l=0,r=count(line);if(!(chain>=0) || !r)return {0,0,Unknown};
        while(l<r){unsigned m=(l+r)/2;if(span(line,m).hi<=chain)l=m+1;else r=m;}
        return l<count(line)?span(line,l):Span{0,0,Unknown};
    }
    bool open(const uint8_t* b,size_t bytes,uint32_t book,uint32_t map,unsigned n){
        *this={};size_t head=18+2*(n+1);if(!b || !n || n>128 || bytes<head || (bytes-head)%5 || std::memcmp(b,"RF01",4) ||
            record_crc(b+8,bytes-8)!=u32(b+4) || book!=u32(b+8) || map!=u32(b+12) || u16(b+16)!=n)return false;
        auto o=b+18;unsigned cap=(bytes-head)/5;if(u16(o) || u16(o+2*n)!=cap)return false;
        for(unsigned j=0;j<n;++j){unsigned l=u16(o+2*j),r=u16(o+2*j+2);if(r<=l || r>cap)return false;
            float last=0;for(;l<r;++l){auto p=b+head+5*l;float end;std::memcpy(&end,p,4);
                if(!(end>last && end<1000000) || p[4]>Bore)return false;
                last=end;}}
        offset=o;rows=b+head;lines=n;return true;
    }
};
enum class RFLevel {Missing,Middle,Strong,Weak};
inline RFLevel reception(unsigned groups,int listed,int seen,int good,int quality){
    if(!groups || good<0 || good>seen || seen>listed || quality<0 || quality>6)return RFLevel::Missing;
    if(seen>=4 && ((quality>=1 && quality<=5) || good>=2))return RFLevel::Strong;
    return (quality==0 || quality==6) && seen<=2?RFLevel::Weak:RFLevel::Middle;
}
// Time brackets in receiver ticks. An incomplete fade supplies an entrance
// and a lower bound on time inside. It becomes ONE completed observation.
struct Fade {
    uint32_t entry=0,exit=0;bool complete=false;unsigned dark=0,zero=0;
};
enum class SkyState {Unavailable,Dark,Signals,Strong};
class RailRadio {
    static constexpr unsigned Limit=4;
    Fade data[Limit]{},pending{};
    int route=-1,previous=0,base=0;unsigned n=0,dim=0,bright=0;
    uint32_t last=0,firstBack=0,scored=0,steady=0,since=0;
    SkyState level=SkyState::Unavailable;
    bool live=false;
    void finish(uint32_t firstLight){
        pending.exit+=(firstLight-pending.exit)/2;pending.complete=true;
        if(n==Limit){std::move(data+1,data+n,data);--n;}
        data[n++]=pending;dim=bright=0;
    }
public:
    int line()const{return route;}
    unsigned pairs()const{return n;}
    bool inside()const{return dim>=2;}
    unsigned count()const{return n+unsigned(inside());}
    const Fade& event(unsigned i)const{return i<n?data[i]:pending;}
    void interrupt(){live=false;previous=base=dim=bright=0;}
    // A pass through a portal already accounts for the change in reception.
    // Use stable intervals away from those brackets for visibility tests.
    SkyState sky(uint32_t now)const{
        if(!live || dim || now-last>6500 || last-steady<10000)return SkyState::Unavailable;
        if(level==SkyState::Dark && last-since<10000)return SkyState::Unavailable;
        if(level==SkyState::Strong && last-since<4500)return SkyState::Signals;
        return level;
    }
    // The survey can start between two summaries. Check the current
    // reports as well, so a signal that just returned vetoes darkness.
    bool consistent(uint32_t now,unsigned groups,int listed,int seen,int good,int quality)const{
        auto state=sky(now);
        if(state==SkyState::Unavailable || (quality!=0 && quality!=6) ||
           reception(groups,listed,seen,good,quality)==RFLevel::Missing)return false;
        if(state==SkyState::Dark)return !seen;
        return state==SkyState::Strong?seen>=4 && good>=2:seen>0;
    }
    // A real position solution can arrive before either of the next
    // five-second summaries. Close the bracket on the old trajectory.
    bool reacquired(uint32_t now,int line){
        if(!inside() || line!=route || now-last>12000)return false;
        finish(bright?firstBack:now);
        interrupt();scored=now;
        return true;
    }
    bool sample(uint32_t now,int line,unsigned groups,int listed,int seen,int good,int quality){
        bool dirty=false;
        if(route!=line){*this={};route=line;dirty=true;}
        if(live && now-last<4000)return false;
        while(n && now-data[0].exit>=600000){
            std::move(data+1,data+n,data);--n;dirty=true;
        }
        // Missing UART traffic, power cuts and a first sample in darkness give
        // no entrance. Require two lit samples before and two after a fade.
        bool missing=reception(groups,listed,seen,good,quality)==RFLevel::Missing;
        if(missing || (live && now-last>12000)){
            dirty|=inside();interrupt();
            if(missing)return dirty;
        }
        bool lit=good>0 || (quality>0 && quality<6);
        SkyState next=quality>0 && quality<6?SkyState::Unavailable:
            !seen?SkyState::Dark:seen>=4 && good>=2?SkyState::Strong:SkyState::Signals;
        if(!live || dim)steady=now;
        if(!live || dim || level!=next)since=now;
        level=next;
        bool low=base && (quality==0 || quality==6) && (!good || (seen<=2 && seen*2<=base));
        if(!low && dim==1){dim=0;base=0;}
        if(low){
            if(!dim){pending={};pending.entry=last+(now-last)/2;}
            ++dim;bright=0;pending.exit=now;
            pending.zero+=!seen;pending.dark+=!good;
            if(dim==2 || (dim>2 && now-scored>=10000))dirty=true;
        }else if(dim && lit){
            if(!bright)firstBack=now;
            if(++bright==2){
                if(inside()){
                    finish(firstBack);dirty=true;
                }
                base=std::min(previous,seen);dim=bright=0;
            }
        }else if(!dim)base=lit?std::min(previous,seen):0;
        previous=lit?seen:0;live=true;last=now;
        if(n && now-scored>=20000)dirty=true;
        if(dirty)scored=now;
        return dirty;
    }
};
}
