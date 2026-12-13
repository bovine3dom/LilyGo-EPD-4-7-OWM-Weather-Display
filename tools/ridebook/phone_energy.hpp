// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "flight_energy.hpp"
#include <ostream>

namespace ridebook::mask {
// The phone test driver sends a chronological prefix of a verified capture,
// then held-out targets at increasing horizons. Only B and P supply fixes.
// A reference can be off route. Keep its original coordinates for scoring.
inline bool phoneStream(std::istream& log,std::istream& commands,std::ostream& out,
                        Maps& maps,Calibration& replay,bool signals,Meetings meets){
    if(!log)return false;
    std::vector<FlightRow> rows;
    FlightRow r;
    while(log.read(reinterpret_cast<char*>(&r),sizeof(r)))rows.push_back(r);
    if(!log.eof() || log.gcount())return false;
    out.precision(9);
    out<<"reports age_ms";
    for(auto& t:trials)if((!t.signals || signals) && t.meetings<=meets)out<<' '<<t.name;
    out<<'\n';
    unsigned origin=0,previous=0,report=0;
    bool anchored=false;
    char op;
    while(commands>>op){
        if(op=='C'){replay.finish();anchored=false;continue;}
        unsigned i;
        if(!(commands>>i))return false;
        if(op=='Y'){
            field::V raw;int sigma;EnergyReturn result;
            if(!(commands>>raw.x>>raw.y>>sigma) || !anchored || i<=previous || i<=report)return false;
            previous=i;
            if(!replay.reference(i,raw,sigma,result)){out<<"unavailable\n";continue;}
            out<<result.reports<<' '<<result.ms-i;
            for(unsigned k=0;k<std::size(trials);++k){
                auto& t=trials[k];if((t.signals && !signals) || t.meetings>meets)continue;
                auto& s=result.score[k];
                out<<' '<<s.observed<<' '<<s.predictiveSpread<<' '<<result.markerError[k];
            }
            out<<'\n';
            continue;
        }
        if(i>=rows.size())return false;
        r=rows[i];
        if(r.tag!=0x31474c52 || r.crc!=record_crc(reinterpret_cast<uint8_t*>(&r),sizeof(r)-4))return false;
        if(op=='R'){
            unsigned dt;
            if(!anchored || r.kind!=2 || !(commands>>dt) || dt<previous || dt<=report)return false;
            r.ms=origin+dt;report=dt;
        }else if(op=='P'){
            // Use only the identity available when the phone fix arrived.
            // Project the unfiltered measurement on the selected service.
            if(!(r.flags&3) || r.line<0)return false;
            FlightRow p;p.boot=r.boot;p.line=r.line;p.date=r.date;p.run=r.run;
            p.kind=1;p.flags=r.flags&3;
            int sigma;
            if(!(commands>>p.utc>>p.ms>>p.x>>p.y>>p.speed>>p.course>>sigma) || sigma<1 || sigma>60)return false;
            auto tt=maps.table(p.line);if(!tt)return false;
            auto plan=tt->plan({p.run,p.date});
            field::V course{};
            if(p.course>=0){float a=p.course*.01745329252f;course={sinf(a),cosf(a)};}
            auto on=maps.lines.on(p.line,{float(p.x),float(p.y)},course,p.speed*.1f,0,400,plan);
            p.sigma=255;
            if(on.line==p.line && on.loc.s>=0){
                p.chain=lroundf(on.loc.s);p.flags|=16;
                p.sigma=uint8_t(std::min(254L,lroundf(sqrtf(sigma*sigma+on.loc.lateral2))));
            }
            r=p;
        }else if(op!='B' || (r.kind!=1 && r.kind!=6))return false;
        if(r.kind==1){origin=r.ms;previous=report=0;anchored=true;replay.recorded(op=='B');}
        replay.row(r);
    }
    return commands.eof() && bool(out);
}
}
