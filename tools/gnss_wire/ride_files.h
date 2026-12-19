// SPDX-License-Identifier: GPL-3.0-only
// Read only the requested FIELDLOG sessions on the badge's FAT32 card.
// The caller supplies sector(), send_bytes() and the card sector count.
#pragma once
#include <stdint.h>
static uint8_t block[512];
static uint32_t fat_start,data_start,clusters,root,spc;
static uint32_t le16(const uint8_t *p){return p[0]|((uint32_t)p[1]<<8);}
static uint32_t le32(const uint8_t *p){return le16(p)|(le16(p+2)<<16);}
static int cluster(uint32_t c){return c>=2 && c-2<clusters;}
static int volume(uint32_t sectors){
    if(!sector(0,block) || le16(block+510)!=0xaa55)return 0;
    uint32_t first=0,limit=sectors;
    if(le16(block+11)!=512 || le16(block+22) || le16(block+17) || !le32(block+36)){
        for(unsigned j=0;j<4;j++){
            const uint8_t* p=block+446+16*j;
            if(!p[4])continue;
            if(first || (p[4]!=11 && p[4]!=12))return 0;
            first=le32(p+8);limit=le32(p+12);
            if(!first || first>=sectors || limit>sectors-first)return 0;
        }
        if(!first || !sector(first,block))return 0;
    }
    uint32_t reserved=le16(block+14),nf=block[16],size=le32(block+36),total=le32(block+32);
    spc=block[13];root=le32(block+44);
    if(le16(block+510)!=0xaa55 || le16(block+11)!=512 || le16(block+17) || le16(block+22) ||
       le16(block+42) || !spc || spc>128 || (spc&(spc-1)) || nf<1 || nf>2 || !reserved ||
       total>limit || total<=reserved || !size || size>(total-reserved)/nf)return 0;
    fat_start=first+reserved;data_start=fat_start+size*nf;
    clusters=(total-reserved-size*nf)/spc;
    return clusters>=65525 && clusters<=0x0ffffff5 && size>=(clusters+129)/128 && cluster(root);
}
static uint32_t next_cluster(uint32_t c){
    if(!cluster(c) || !sector(fat_start+c/128,block))return 0;
    return le32(block+4*(c%128))&0x0fffffff;
}
static uint32_t address(uint32_t c,unsigned s){return data_start+(c-2)*spc+s;}
// Return 0 for an absent name and -1 for an invalid chain or read failure.
static int lookup(uint32_t dir,const char name[11],uint32_t* found,uint32_t* size){
    for(unsigned hops=0;hops<64 && cluster(dir);++hops){
        for(unsigned s=0;s<spc;++s){
            if(!sector(address(dir,s),block))return -1;
            for(unsigned pos=0;pos<512;pos+=32){
                const uint8_t *p=block+pos;
                if(!p[0])return 0;
                if(p[0]==0xe5 || (p[11]&8) || !!(p[11]&16)!=(size==0))continue;
                int same=1;
                for(int j=0;j<11;j++)if(p[j]!=name[j])same=0;
                if(!same)continue;
                *found=le16(p+26)|(le16(p+20)<<16);
                if(size)*size=le32(p+28);
                return cluster(*found)?1:-1;
            }
        }
        dir=next_cluster(dir);
        if(dir>=0x0ffffff8)return 0;
    }
    return -1;
}
static void hexname(char name[11],uint32_t id){
    for(int k=7;k>=0;k--,id>>=4)name[k]="0123456789ABCDEF"[id&15];
}
#ifdef RIDE_WINDOW
// The recorder appends a directory after each restart. Match BOTH known
// endpoints before exporting any data. Inspect only direct FIELDLOG
// children with the recorder's eight uppercase hex digits.
enum { RideLimit=8 };
static unsigned ride_window(uint32_t dir,uint32_t first,uint32_t last,uint32_t ids[RideLimit]){
    unsigned count=0;
    for(unsigned hops=0;hops<64 && cluster(dir);++hops){
        for(unsigned s=0;s<spc;++s){
            if(!sector(address(dir,s),block))return 0;
            for(unsigned pos=0;pos<512;pos+=32){
                const uint8_t* p=block+pos;
                if(!p[0])return 0;
                if((p[11]&24)!=16 || p[8]!=' ' || p[9]!=' ' || p[10]!=' ')continue;
                uint32_t id=0;
                for(int i=0;i<8;i++){
                    unsigned c=p[i];
                    if(c>='0' && c<='9')id=id*16+c-'0';
                    else if(c>='A' && c<='F')id=id*16+c-'A'+10;
                    else{id=0;break;}
                }
                if(!id || (!count && id!=first))continue;
                if(count==RideLimit)return 0;
                for(unsigned j=0;j<count;++j)if(ids[j]==id)return 0;
                ids[count++]=id;
                if(id==last)return count;
            }
        }
        dir=next_cluster(dir);
    }
    return 0;
}
#endif
// One long ride can fill the whole transfer budget. Keep the same
// aggregate byte limit for named sessions and restart windows.
enum { RideParts=8 };
static uint32_t ride_remaining=8u<<20;
static int ride_session(uint32_t folder,uint32_t boot){
    char name[]="           ";
    uint32_t dir;
    hexname(name,boot);
    int status=lookup(folder,name,&dir,0);
    if(status<=0)return status;
    name[8]='R';name[9]='I';name[10]='D';
    for(uint32_t part=1;part<=RideParts+1;part++){
        hexname(name,part);
        uint32_t file,left;
        status=lookup(dir,name,&file,&left);
        if(status<=0)return status;
        if(part>RideParts || !left || left>1048576 || left%80 || left>ride_remaining)return -1;
        ride_remaining-=left;
        uint32_t header[]={boot,part,left};
        while(left){
            if(!cluster(file))return -1;
            for(unsigned s=0;s<spc && left;s++){
                if(!sector(address(file,s),block))return -1;
                if(left==header[2]){
                    if(le32(block)!=0x31474c52 || le32(block+4)!=boot ||
                       !send_bytes((const uint8_t*)header,sizeof(header)))return -1;
                }
                unsigned n=left>512?512:left;
                if(!send_bytes(block,n))return -1;
                left-=n;
            }
            if(left)file=next_cluster(file);
        }
    }
    return -1;
}
