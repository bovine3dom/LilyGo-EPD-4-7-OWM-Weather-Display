// SPDX-License-Identifier: GPL-3.0-only
#include <Arduino.h>
#include <cassert>
#include <cstdio>
#include <vector>

enum { LOW,HIGH,OUTPUT,INPUT,MSBFIRST,SPI_MODE0 };
bool powered=true;
int modes[48]{},levels[48]{};
unsigned waited=0;
void delay(unsigned n){waited+=n;}
void digitalWrite(int p,int value){
    assert(p!=21 && (powered || p==12 || value==LOW));levels[p]=value;
}
void pinMode(int p,int mode){assert(p!=21 && (powered || mode==INPUT || p==12 || !levels[p]));modes[p]=mode;}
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
    puts("SD park: rail states, exact packets, sync guards and error cleanup passed.");
}
