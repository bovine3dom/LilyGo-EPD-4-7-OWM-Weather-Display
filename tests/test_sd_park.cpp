// SPDX-License-Identifier: GPL-3.0-only
#include <Arduino.h>
#include <cassert>
#include <cstdio>
#include <vector>
#include <string>

enum { LOW,HIGH,OUTPUT,INPUT,MSBFIRST,SPI_MODE0,INPUT_PULLDOWN,OUTPUT_OPEN_DRAIN };
using gpio_num_t=int;
constexpr int ESP_OK=0;
bool powered=true;
int modes[48]{},levels[48]{};
unsigned waited=0;
void delay(unsigned n){waited+=n;}
void digitalWrite(int p,int value){
    assert(p!=21 && (powered || p==12 || value==LOW));levels[p]=value;
}
void pinMode(int p,int mode){
    assert(p!=21 || mode==INPUT || mode==INPUT_PULLDOWN);
    assert(powered || mode==INPUT || p==12 || !levels[p]);modes[p]=mode;
}
unsigned latches=0;
int failedPin=-1,reads=0;
bool released=false,offAfterRelease=false;
int gpio_hold_en(int p){
    assert(powered && (p==12 || p==13 || p==14) && modes[p]==OUTPUT && levels[p]==(p==12));
    if(p==failedPin)return -1;
    latches|=1u<<p;return ESP_OK;
}
void gpio_hold_dis(int p){
    assert(latches&(1u<<p));latches&=~(1u<<p);
}
unsigned analogReadMilliVolts(int p){
    assert(!latches && (p==1 || p==13 || p==14) && modes[p]==INPUT && modes[12]==OUTPUT && levels[12]);
    ++reads;return powered?3100:30;
}
bool gpsPower(bool on){assert(!on);offAfterRelease=released;powered=on;return true;}
void releaseRadioPins(){
    assert(!released);released=true;
    for(int p:{12,13,14,21,46,1})pinMode(p,INPUT);
}
struct Port{
    std::string sent;
    size_t print(const char* b){assert(powered);sent+=b;return sent.size();}
    void flush(bool){}
} Serial1;
int digitalRead(int p){return levels[p];}
struct SPISettings{
    SPISettings(int hz,int order,int mode){assert(hz==400000 && order==MSBFIRST && mode==SPI_MODE0);}
};
struct Bus {
    bool active=false,open=false;
    int bad=-1;
    std::vector<uint8_t> bytes;
    void begin(int clock,int in,int out){
        assert(clock==14 && in==21 && out==13 && powered && levels[12] && levels[46]);open=true;
    }
    void beginTransaction(SPISettings){assert(open);active=true;}
    uint8_t transfer(uint8_t b){
        assert(active && powered && levels[46]);
        int n=int(bytes.size());bytes.push_back(b);
        if(n==bad)return 3;
        if(n==17 || n==18)return 0;
        if(n==27)return 1;
        return 0xff;
    }
    void endTransaction(){assert(active && levels[12]);active=false;}
    void end(){assert(!active);open=false;}
} SPI;
#include "../firmware/atlas_pro/src/sd_park_device.inc"

int main(){
    using namespace sdPark;
    for(unsigned m=1;m<=9;++m){
        SPI={};waited=0;powered=true;
        assert(!prepare(m,false) && SPI.bytes.empty());
        assert(prepare(m,true) && !SPI.open);
        assert(waited==(m==Settle?2000:0));
        std::vector<uint8_t> expect;
        if(m==Clocks || m==Status || m==Idle || m==PoweredIdle){
            expect.resize(11,255);
            if(m!=Clocks)expect.insert(expect.end(),{0x4d,0,0,0,0,0x0d,255,255});
            if(m==Idle || m==PoweredIdle)expect.insert(expect.end(),{255,255,0x40,0,0,0,0,0x95,255});
            expect.insert(expect.end(),16,255);
        }
        assert(expect==SPI.bytes);
        powered=keepPower(m);
        for(int p:{12,13,14,46}){modes[p]=INPUT;levels[p]=0;}
        pins(m);report(m);assert(modes[13]==INPUT && modes[14]==INPUT);
    }
    powered=true;
    for(int bad:{2,17,18,20,27}){
        SPI={};SPI.bad=bad;
        assert(!prepare(Idle,true) && !SPI.open && levels[12]==HIGH);
        if(bad<27)assert(reset==-1);
    }
    for(unsigned m=10;m<=18;++m){
        for(bool safe:{false,true}){
            powered=true;released=offAfterRelease=false;reads=0;Serial1.sent.clear();
            int rail=park(m,safe);
            assert(released && rail==(safe?int(keepPower(m)):-1));
            assert(powered==(safe && keepPower(m)));
            assert(offAfterRelease==(safe && (m==Early || m==Pull || m==ResetLow || m==ReleaseFirst)));
            assert(latches==held && bool(latches)==safe);
            assert((modes[1]==OUTPUT_OPEN_DRAIN)==(safe && (m==ResetLow || m==PoweredReset)));
            assert(Serial1.sent==(safe && m==Standby?"$PCAS12,18*27\r\n":""));
            report(m);
            assert(!latches && !held && modes[1]==INPUT && modes[21]==INPUT);
            assert(reads==((m==ReleaseFirst || m==PoweredProbe)?24:0));
        }
    }
    for(int p:{12,14,13}){
        failedPin=p;powered=true;released=false;
        assert(park(Early,true)==-1 && !powered);
        report(Early);assert(!latches && !held);
    }
    puts("SD park: rail states, exact packets, pin holds, sync guards and error cleanup passed.");
}
