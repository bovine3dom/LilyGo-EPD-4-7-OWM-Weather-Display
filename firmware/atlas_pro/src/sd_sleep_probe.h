// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <Arduino.h>

namespace badge::card {
// One USB-armed comparison inside BOOT sleep, after the last verified card
// close and radio shutdown. The gauge works while the application sleeps.
struct SleepProbe {
    static constexpr unsigned Select=12, Clock=14, In=21, Out=13;
    enum Phase {Normal, SelectedHigh, ClockLow, CommandUp, DataUp, DataDown};
    static constexpr Phase plan[]={Normal,SelectedHigh,ClockLow,CommandUp,DataUp,DataDown,ClockLow,Normal};
    static constexpr const char* names[]={"normal","cs-high","clock-low","mosi-up","both-up","both-down"};
    static constexpr unsigned PerStep=2, Count=PerStep*sizeof(plan)/sizeof(*plan);
    static constexpr uint32_t PeriodUs=10000000;
    struct Reading {uint32_t elapsed;int current,average,mv;unsigned levels;};
    Reading data[Count]{};
    bool armed=false,active=false;
    uint32_t armedAt=0,start=0;
    unsigned n=0;
    const char* state=nullptr;

    void arm(uint32_t now){armedAt=now;armed=true;}
    void begin(uint32_t now,bool safe){
        if(!armed)return;
        armed=false;
        if(!safe || now-armedAt>=20*60*1000u)return;
        n=0;start=now;state="running";active=true;
        // First record the existing pin state without configuring anything.
    }
    static void pins(Phase phase){
        // CS belongs only to the powered card. Preload high before enabling
        // the driver. The other three pins also reach the unpowered SX1262.
        digitalWrite(Select,HIGH);pinMode(Select,OUTPUT);
        if(phase==Normal || phase==SelectedHigh)pinMode(Clock,INPUT);
        else{digitalWrite(Clock,LOW);pinMode(Clock,OUTPUT);}
        // Never drive either data line. Compare weak internal pulls only.
        pinMode(Out,phase==DataDown?INPUT_PULLDOWN:phase==CommandUp || phase==DataUp?INPUT_PULLUP:INPUT);
        pinMode(In,phase==DataDown?INPUT_PULLDOWN:phase==DataUp?INPUT_PULLUP:INPUT);
        if(phase==Normal)pinMode(Select,INPUT_PULLUP);
    }
    void stop(const char* reason){
        if(!active)return;
        pins(Normal);active=false;state=reason;
    }
    void sample(uint32_t now,bool safe,int ma,int avg,int mv){
        if(!active)return;
        if(!safe || ma<0 || avg<0){stop("guard");return;}
        unsigned bits=(digitalRead(Select)<<3)|(digitalRead(Clock)<<2)|(digitalRead(Out)<<1)|digitalRead(In);
        data[n++]={now-start,int16_t(ma),int16_t(avg),mv,bits};
        if(n==Count)stop("complete");
        else if(n%PerStep==0)pins(plan[n/PerStep]);
    }
    void report()const{
        if(!state)return;
        Serial.printf("SDPINS state=%s samples=%u expected=%u\n",state,n,Count);
        for(unsigned i=0;i<n;++i){
            auto& r=data[i];
            Serial.printf("SDPINS step=%u mode=%s elapsed_ms=%u mA=%d avg_mA=%d mV=%d pins=%x\n",
                          i/PerStep,names[plan[i/PerStep]],unsigned(r.elapsed),r.current,r.average,r.mv,r.levels);
        }
    }
};
}
