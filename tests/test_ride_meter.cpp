// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/ride_meter.hpp"
#include "../tools/ridebook/station_gate.hpp"
#include "../tools/ridebook/ride_record.hpp"
#include <cassert>
#include <iostream>
using namespace ridebook;
extern "C" { uint8_t ride_meter_layout_bytes[sizeof(RideMeter)]; }
int main(){
    StationGate g;Anchor a[]={{111,100,0,0},{222,900,800,0}};
    assert(g.locate(a,2,110,15,0,9)==111);
    assert(g.locate(a,2,350,240,40,9)==111);
    // Test the footprint including receiver uncertainty. A broad fix can
    // still support the platform near its centre.
    assert(g.locate(a,2,110,20,0,70)==111);
    assert(g.locate(a,2,110,320,0,9)==111);
    assert(!g.locate(a,2,110,320,0,120));
    assert(!g.locate(a,2,110,20,0,300));assert(!g.locate(a,2,100,550,0,9));
    Anchor b[]={{111,100,0,0},{222,180,80,0}};assert(!g.locate(b,2,145,30,0,4));

    RideMeter m;for(int t=0;t<5;++t)m.fix(t*1000,60,0);
    for(int t=5;t<88;++t)m.fix(t*1000,0,111);
    Visit open;assert(m.current_stop(open) && open.observed_ms()==82000 && open.arrival_seen && !open.departure_seen);
    m.fix(88000,12,111);assert(m.visit_count==0);m.fix(89000,22,0);assert(!m.current_stop(open));
    assert(m.visit_count==1 && m.visits[0].station==111 && m.visits[0].observed_ms()==83000);
    assert(m.visits[0].arrival_seen && m.visits[0].departure_seen && m.missing_ms()==0);
    int saves=0;assert(!m.new_trip(90000,[&](const RideMeter& end){++saves;return end.visit_count==0;}));
    assert(m.visit_count==1 && m.elapsed_ms==89000);
    assert(m.new_trip(90000,[&](const RideMeter& end){++saves;return end.visit_ms==83000 && end.missing_ms()==1000;}));
    assert(m.new_trip(90001,[&](const RideMeter&){++saves;return false;}) && saves==2 && !m.visit_count);
    m=RideMeter();m.fix(0,36,0);m.fix(3000,36,0);m.fix(6000,36,0);m.fix(9000,36,0);
    for(int t=9010;t<=10000;t+=10)m.fix(t,100,0);
    assert(m.moving_quantile(50)==36 && m.moving_quantile(90)==36 && m.moving_quantile(95)==100);
    m.fix(10000,500,0);m.fix(9999,499,0);assert(m.elapsed_ms==10000 && m.moving_ms==10000);
    m.fix(16000,36,0);m.fix(17000,NAN,0);m.fix(18000,0,0);assert(m.missing_ms()==8000);
    // Already dwelling on boot, loss of GPS, then a confirmed departure. Two observed lower bounds.
    m=RideMeter();for(int t=0;t<=12;++t)m.fix(1000*t,0,111);
    for(int t=50;t<=60;++t)m.fix(1000*t,0,111);
    m.fix(61000,15,111);m.fix(62000,30,0);
    assert(m.visit_count==2 && !m.visits[0].arrival_seen && !m.visits[0].departure_seen && m.visits[0].observed_ms()==12000);
    assert(!m.visits[1].arrival_seen && m.visits[1].departure_seen && m.visits[1].observed_ms()==11000);
    assert(m.missing_ms()==38000);
    uint32_t start=0xfffff000;m=RideMeter(start);for(unsigned t=0;t<=12;++t)m.fix(start+1000*t,0,222);
    assert(m.new_trip(start+13000,[](const RideMeter& e){return e.visits[0].station==222 && !e.visits[0].departure_seen && e.visits[0].observed_ms()==12000 && e.elapsed_ms==13000;}));
    m=RideMeter();for(unsigned i=0;i<RideMeter::Slots+3;++i){
        uint32_t t=i*14000;m.fix(t,35,0);for(int j=1;j<=10;++j)m.fix(t+1000*j,0,111);
        m.fix(t+11000,8,111);m.fix(t+12000,35,0);
    }
    assert(m.visit_count==RideMeter::Slots && m.excess_visits==3);
    std::array<uint8_t,MaxRecord> record{};Identity tag{3,0,20261210,4,0xabcd,"IR35 2369"};
    assert(m.new_trip((RideMeter::Slots+3)*14000,[&](const RideMeter& end){
        size_t used=encode_record(record.data(),record.size(),end,tag);
        assert(used==64+13*RideMeter::Slots+std::strlen(tag.label) && valid_record(record.data(),used));
        for(size_t n=0;n<used;++n)assert(!valid_record(record.data(),n));
        record[60]^=1;assert(!valid_record(record.data(),used));
        assert(!encode_record(record.data(),25,end,tag));return true;
    }));
    m=RideMeter();m.fix(0,40,0);
    for(int t=1;t<=20;++t)m.fix(t*1000,t==13?7:0,111); // one speed spike while stationary
    m.fix(21000,8,111);m.fix(22000,22,0);assert(m.visit_count==1 && m.visit_ms==20000);
    m=RideMeter();for(int t=0;t<=20;++t)m.fix(t*1000,t%4==0?4:0,111);
    m.fix(21000,12,111);m.fix(22000,24,0);assert(!m.visit_count); // frequent rolling interrupts confirmation
    // A weak burst can drop the station ID. It supplies neither end of a new visit.
    m=RideMeter();
    for(unsigned t=0;t<=40;++t){
        bool spike=t==10 || t==11 || t==20 || t==21;
        m.fix(t*1000,spike?9:0,spike?0:111);
    }
    assert(m.current_stop(open) && !open.arrival_seen && open.observed_ms()==40000 && !m.visit_count);
    assert(!m.checking_departure(0) && m.checking_departure(6));
    m.fix(41000,6,111);assert(m.checking_departure(NAN) && m.checking_departure(0));
    m.fix(42000,7,111);m.fix(43000,8,0);m.fix(44000,11,0);
    assert(!m.checking_departure(12));
    assert(m.visit_count==1 && m.visits[0].departure_seen && m.visits[0].last_ms==41000);
    // Loss of reception ends the pending attempt. A later fast speed belongs to another interval.
    m=RideMeter();for(unsigned t=0;t<=10;++t)m.fix(t*1000,0,111);
    m.fix(11000,8,0);m.gap(12000);m.resume(13000,1000);m.fix(14000,24,0);
    for(unsigned t=15;t<=25;++t)m.fix(t*1000,0,111);
    assert(m.visit_count==1 && !m.visits[0].departure_seen && m.visits[0].last_ms==10000);
    assert(m.current_stop(open) && !open.arrival_seen);
    std::cout << "RideMeter host bytes: " << sizeof(m) << "; observed dwell: 83 s; archive/reset, gaps, quantiles and gates passed\n";
}
