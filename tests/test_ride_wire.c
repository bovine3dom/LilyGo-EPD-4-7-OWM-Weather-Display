// SPDX-License-Identifier: GPL-3.0-only
// Sparse SDHC fixture. The second half of a record crosses a fragmented chain.
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <zlib.h>

enum { FIRST=2048,COUNT=70200,RES=32,FAT=550,BASE=FIRST+RES+FAT,BOOT=0x8f996af5 };
static uint8_t mbr[512],vbr[512],fat[512],disk[8][512],wire[2048];
static unsigned used;
static int sector(uint32_t n,uint8_t* out){
    if(n==0)memcpy(out,mbr,512);
    else if(n==FIRST)memcpy(out,vbr,512);
    else if(n==FIRST+RES)memcpy(out,fat,512);
    else if(n>=BASE && n<BASE+8)memcpy(out,disk[n-BASE],512);
    else return 0;
    return 1;
}
static int send_bytes(const uint8_t* p,unsigned n){
    assert(n<=sizeof(wire)-used);
    memcpy(wire+used,p,n);used+=n;return 1;
}
#define RIDE_WINDOW
#include "../tools/gnss_wire/ride_files.h"
static void put(uint8_t* b,uint32_t v){for(int i=0;i<4;i++,v>>=8)b[i]=v;}
static void entry(uint8_t* d,const char* name,int c,int size){
    memcpy(d,name,11);d[11]=size?32:16;d[26]=c;put(d+28,size);
}
int main(void){
    mbr[510]=vbr[510]=85;mbr[511]=vbr[511]=170;mbr[450]=12;
    put(mbr+454,FIRST);put(mbr+458,COUNT);
    vbr[12]=2;vbr[13]=1;vbr[14]=RES;vbr[16]=1;put(vbr+32,COUNT);put(vbr+36,FAT);put(vbr+44,2);
    entry(disk[0],"FIELDLOG   ",3,0);
    entry(disk[1],"8F996AF5   ",4,0);
    entry(disk[2],"00000001RID",5,880);
    put(fat+20,9);
    uint8_t data[880]={0};
    for(unsigned i=0;i<sizeof(data);i+=80){
        put(data+i,0x31474c52);put(data+i+4,BOOT);put(data+i+8,500*i);
        put(data+i+76,crc32(0,data+i,76));
    }
    memcpy(disk[3],data,512);memcpy(disk[7],data+512,sizeof(data)-512);
    assert(!volume(FIRST+COUNT-1) && volume(FIRST+COUNT));
    uint32_t folder=0;
    assert(lookup(root,"FIELDLOG   ",&folder,0)==1 && folder==3);
    uint32_t ids[RideLimit];
    entry(disk[1]+32,"ABX00003   ",4,0);
    entry(disk[1]+64,"ABC00003RID",4,80);
    entry(disk[1]+96,"ABC00004   ",4,0);
    entry(disk[1]+128,"ABC00005   ",4,0);
    assert(ride_window(folder,BOOT,0xabc00005,ids)==3);
    assert(ids[0]==BOOT && ids[1]==0xabc00004 && ids[2]==0xabc00005);
    assert(!ride_window(folder,0xabc00004,BOOT,ids) && !ride_window(folder,BOOT,0xabc00006,ids));
    assert(!ride_session(folder,BOOT+1) && !used);
    assert(!ride_session(folder,BOOT) && used==12+sizeof(data));
    assert(le32(wire)==BOOT && le32(wire+4)==1 && le32(wire+8)==sizeof(data));
    assert(memcmp(wire+12,data,sizeof(data))==0);
    used=0;disk[3][4]^=1;assert(ride_session(folder,BOOT)<0 && !used);disk[3][4]^=1;
    put(fat+20,0xfffffff);assert(ride_session(folder,BOOT)<0);
    used=0;put(disk[2]+28,1048561);assert(ride_session(folder,BOOT)<0 && !used);
    for(unsigned i=1;i<=9;++i){
        char name[]="00000000RID";hexname(name,i);
        entry(disk[2]+32*(i-1),name,5,80);
    }
    used=0;assert(ride_session(folder,BOOT)<0 && used==8*(12+80));
    disk[2][8*32]=0;
    used=0;ride_remaining=8*80;
    assert(!ride_session(folder,BOOT) && used==8*(12+80) && !ride_remaining);
    used=0;assert(ride_session(folder,BOOT)<0 && !used);
    memcpy(mbr,vbr,512);assert(volume(COUNT));
    return 0;
}
