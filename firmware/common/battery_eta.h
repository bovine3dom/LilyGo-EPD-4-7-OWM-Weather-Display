// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>

namespace h752 {
enum class Flow { Unknown, Fill, Drain, Full };
struct ClockWords { int empty,full,remaining,capacity; }; // minutes, minutes, mAh, mAh
struct PowerReading {
    bool valid; int soc,net,average; // signed mA, decoded only after successful I2C reads
    bool input,charging,done;
    ClockWords clock;
};
struct BatteryTime {
    Flow flow; int minutes; bool approximate;
    constexpr BatteryTime(Flow f=Flow::Unknown,int m=-1,bool approx=false):flow(f),minutes(m),approximate(approx){}
};
class BatteryClock {
    Flow previous=Flow::Unknown;uint32_t since=0;
public:
    BatteryTime update(const PowerReading& s,uint32_t now){
        Flow f=Flow::Unknown;
        if(s.valid){
            if(s.net< -8) f=Flow::Drain; // USB can power the board while the cell supplies part of the load.
            else if(s.input && s.done)f=Flow::Full;
            else if(s.input && s.charging)f=Flow::Fill;
            else if(!s.input && s.net<=5)f=Flow::Drain;
        }
        if(f!=previous){since=now;previous=f;}
        BatteryTime out{f,-1,false};if(f==Flow::Full){out.minutes=0;return out;}
        if(f==Flow::Unknown || now-since<5000)return out;
        bool fill=f==Flow::Fill;auto w=s.clock;int t=fill?w.full:w.empty;
        // The TI gauge uses 65535 for the opposite power direction. The average can lag a USB change.
        if((fill && s.average<=0) || (!fill && s.average>=0))return out;
        if(t>0 && t<65535){out.minutes=t;return out;}
        if(t==0 && (fill?s.soc>=99:s.soc<=1)){out.minutes=0;return out;}
        if(!fill && now-since>=30000 && s.average<=-20 && s.net<=-8 &&
           w.remaining>0 && w.capacity>0 && w.capacity<65535 && w.remaining<=w.capacity){
            out.minutes=(60*w.remaining+(-s.average)/2)/(-s.average);out.approximate=true;
        }
        // Charging uses the gauge's taper-aware model. The current limit alone cannot predict completion.
        return out;
    }
};
inline void duration(char (&dst)[10],int m){
    if(m<0){snprintf(dst,sizeof(dst),"--");return;}
    if(m<1){snprintf(dst,sizeof(dst),"<1m");return;}
    if(m>=12)m=5*((m+2)/5); // coarser than individual gauge refreshes
    if(m<60)snprintf(dst,sizeof(dst),"%dm",m);
    else if(m<1440)snprintf(dst,sizeof(dst),"%dh%02d",m/60,m%60);
    else snprintf(dst,sizeof(dst),"%dd%02dh",std::min(m/1440,99),m%1440/60);
}
// A private one-cell glyph after printable ASCII. Scale and north stay on the base plane.
constexpr char ChargeGlyph=0x7f;
inline void footer(char (&out)[37],int speed,int soc,BatteryTime b,bool asleep,bool estimated=false){
    char v[10]="-- km/h",level[6]="--%",dt[10],eta[19];
    if(!asleep && speed>=0)snprintf(v,sizeof(v),estimated?"~%d km/h":"%d km/h",std::min(999,speed));
    if(soc>=0 && soc<=100)snprintf(level,sizeof(level),"%d%%",soc);
    if(asleep){snprintf(out,sizeof(out),"Asleep  %s",level);return;}
    if(b.flow==Flow::Full)snprintf(eta,sizeof(eta),"full");
    else if(b.flow==Flow::Unknown)snprintf(eta,sizeof(eta),"--");
    else{duration(dt,b.minutes);
        if(b.flow==Flow::Fill)snprintf(eta,sizeof(eta),"%c %s",ChargeGlyph,dt);
        else snprintf(eta,sizeof(eta),"%s%s left",b.approximate?"~":"",dt);}
    snprintf(out,sizeof(out),"%s  %s  %s",v,level,eta);
}
}
