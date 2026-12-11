// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/card_layout.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <map>
using namespace badge::card;
using Block=std::array<uint8_t,512>;
struct Disk {std::map<uint32_t,Block> data;unsigned reads=0,cap=400000;uint32_t fault=UINT32_MAX;
    Layout check(){reads=0;auto a=inspect(cap,[&](uint32_t n,uint8_t* b){assert(n<cap && ++reads<80);if(n==fault)return false;memcpy(b,data[n].data(),512);return true;});return a;}};
static void put(uint8_t* p,uint32_t n){p[0]=n;p[1]=n>>8;p[2]=n>>16;p[3]=n>>24;}
static void sign(Block& s){s[510]=85;s[511]=170;}
static void fat(Block& s){sign(s);s[0]=0xeb;s[12]=2;s[13]=8;s[14]=32;s[16]=2;put(s.data()+32,100000);put(s.data()+36,1024);}
static void part(Block& s,unsigned i,unsigned type,uint32_t at,uint32_t n){sign(s);auto e=s.data()+446+16*i;e[4]=type;put(e+8,at);put(e+12,n);}
int main(){Disk d;auto a=d.check();assert(a.sector0 && !a.n);d.fault=0;assert(!d.check().sector0);d.fault=UINT32_MAX;
    fat(d.data[0]);a=d.check();assert(a.n==1 && a.volumes[0].fs==Fs::Fat && !strcmp(a.table,"whole-card"));
    d.data.clear();part(d.data[0],0,12,2048,200000);fat(d.data[2048]);part(d.data[0],1,131,210000,3000);
    auto& sb=d.data[210002];put(sb.data()+4,1024);sb[56]=0x53;sb[57]=0xef;a=d.check();assert(a.n==2 && !strcmp(a.table,"MBR") && a.volumes[0].fs==Fs::Fat && a.volumes[1].fs==Fs::Ext);
    part(d.data[0],2,12,UINT32_MAX-1,3000);assert(d.check().n==2);
    d.data.clear();auto& e=d.data[0];sign(e);memcpy(e.data()+3,"EXFAT   ",8);put(e.data()+72,100000);put(e.data()+88,1024);put(e.data()+92,1000);put(e.data()+96,3);e[108]=9;e[109]=6;
    a=d.check();assert(a.n==1 && a.volumes[0].fs==Fs::Exfat && a.volumes[0].rootSectorRead);d.fault=1088;a=d.check();assert(a.n==1 && !a.volumes[0].rootSectorRead);d.fault=UINT32_MAX;
    put(e.data()+96,999999);assert(!d.check().n);d.data.clear();part(d.data[0],0,238,1,399999);auto& h=d.data[1];memcpy(h.data(),"EFI PART",8);put(h.data()+12,92);put(h.data()+72,2);put(h.data()+80,128);put(h.data()+84,128);
    auto& g=d.data[2];g[0]=7;put(g.data()+32,4096);put(g.data()+40,204095);fat(d.data[4096]);a=d.check();assert(!strcmp(a.table,"GPT") && a.n==1 && a.volumes[0].fs==Fs::Fat);
    put(h.data()+72,UINT32_MAX);assert(!d.check().n);puts("Bounded whole-card, MBR, GPT, FAT, exFAT, ext and read-failure checks passed.");}
