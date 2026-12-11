// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/gnss_probe.h"
#include "../firmware/atlas_pro/src/raw_flight.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace badge;
using S=CasicSample;using Bytes=std::vector<uint8_t>;
struct IO {Bytes* data;bool safe(){return true;}bool read(unsigned at,void* out,unsigned n){if(at+n>data->size())return false;memcpy(out,data->data()+at,n);return true;}
 bool write(unsigned at,const void* src,unsigned n){if(at+n>data->size())return false;memcpy(data->data()+at,src,n);return true;}};
using Log=FlightLog<IO>;
static Bytes cas(int cl,int id,Bytes p){uint16_t size=p.size();assert(!(size%4));Bytes b{0xba,0xce,uint8_t(size),uint8_t(size>>8),uint8_t(cl),uint8_t(id)};
    b.insert(b.end(),p.begin(),p.end());uint32_t sum=0;for(unsigned i=2;i<b.size();++i)sum+=uint32_t(b[i])<<(8*((i-2)%4));
    for(int i=0;i<4;++i)b.push_back(uint8_t(sum>>(8*i)));
    return b;}
struct Trial {
    Bytes flash=Bytes(Log::Size,255);Log log{{&flash}};ReceiverProbe probe{};Bytes tx;std::vector<S> replies;
    uint32_t now=UINT32_MAX-9000;unsigned saves=0,commands=0,accepted=0,validGps=0;
    Trial(){assert(log.arm());}
    void input(const Bytes& data){for(auto c:data){bool binary=probe.byte(c,now,[&](uint32_t round,S::Part part,const uint8_t* p,unsigned n){
        ++saves;unsigned start=log.next,k=RawFlight::append(log,17,now,round,part,p,n);assert(k==(n+53)/54);
        Bytes rebuilt;for(unsigned i=0;i<k;++i){FlightRow r;assert(log.io.read(Log::Data+(start+i)*80,&r,80));
            assert(r.tag==0x31474c52 && r.boot==17 && r.ms==now && r.utc==round && r.kind==10 && r.flags==part);
            assert(r.view==1 && r.sigma==i && r.groups==k && r.listed>0 && r.listed<=54 && (i==k-1 || r.listed==54));
            assert(r.crc==ridebook::record_crc((uint8_t*)&r,76));auto b=(uint8_t*)&r+16;rebuilt.insert(rebuilt.end(),b,b+r.listed);}
        assert(rebuilt==Bytes(p,p+n));return k;});if(!binary)++accepted;}}
    void tick(unsigned dt=0,bool enable=true){now+=dt;probe.survey.tick(now,enable,false,[&](const uint8_t* b,size_t n){tx.assign(b,b+n);++commands;},[&](const S& s,bool){replies.push_back(s);},RawFlight::room(log));}
    void ack(bool ok=true,uint8_t cmd=1){input(cas(5,ok?1:0,{6,cmd,0,0}));}
    void check(int cl,int id,unsigned dt=2500){unsigned n=commands;tick(dt);assert(commands==n+1 && tx==cas(6,1,{uint8_t(cl),uint8_t(id),255,255}));}
    void response(int cl,int id,Bytes data){input(cas(cl,id,data));ack();tick();assert(replies.back().result==S::Ok);}
    void start(){tick();tick(12000);assert(tx==cas(6,7,{}));Bytes cfg(44);cfg[13]=5;ack(true,7);input(cas(6,7,cfg));tick();assert(!saves);
        check(1,0);response(1,0,Bytes(80));check(1,0x20);response(1,0x20,Bytes(8));check(1,0x22);Bytes gl(8);gl[6]=2;response(1,0x22,gl);
        check(10,9);ack(false);tick();assert(replies.back().result==S::Nack);
        check(1,0x11);response(1,0x11,Bytes(64));check(1,3);response(1,3,Bytes(80));check(1,2);response(1,2,Bytes(72));}
};
static Bytes large(bool ranges){unsigned w=ranges?32:48;Bytes b(16+32*w);b[ranges?11:10]=32;double tow=518400;memcpy(b.data(),&tow,8);b[8]=0x90;b[9]=9;
    for(unsigned i=0;i<32;++i){auto p=b.data()+16+i*w;for(unsigned j=0;j<w;++j)p[j]=uint8_t(i*17+j);
        if(ranges){p[20]=0;p[21]=i+1;p[30]=i%2;}else{p[40]=i+1;p[42]=0;}}
    if(!ranges){const char fake[]="$GNRMC,093025,A,4700.00,N,00900.00,E,20,45,111226,,,A*01\r\n";memcpy(b.data()+35,fake,sizeof(fake)-1);}
    return b;}
int main(int argc,char** argv){Trial t;t.start();t.check(3,0x11);auto b=large(false),r=large(true);auto bad=cas(3,0x11,b);bad.back()^=1;auto n=t.saves;t.input(bad);assert(t.saves==n);
    t.response(3,0x11,b);t.check(3,0x10,0);t.ack();t.input(cas(3,0x10,r));t.tick();assert(t.replies.back().part==S::Ranges && t.replies.back().c==16);
    t.check(3,0x11,0);t.response(3,0x11,b);assert(t.probe.survey.wantReference(t.now) && !t.probe.survey.wantReference(t.now+12001));
    assert(t.accepted==0 && t.log.next>75 && t.log.next<128);t.input({'$','G','P'});assert(t.accepted==3);
    n=t.commands;t.tick(60001);assert(t.commands==n);t.tick(450000);assert(t.tx==cas(6,1,{1,0,255,255})); // byte budget stretches the round
    t.tick(0,false);t.tick(600000);assert(t.commands==n+1);t.probe.reset();assert(t.probe.family==ReceiverProbe::Unidentified);
    if(argc==2){auto f=fopen(argv[1],"wb");assert(f && fwrite(t.flash.data()+Log::Data,80,t.log.next,f)==t.log.next);assert(!fclose(f));}
    t.log.next=Log::Capacity-RawFlight::Reserve-1;assert(!RawFlight::room(t.log));assert(!RawFlight::append(t.log,17,1,1,S::Ranges,r.data(),r.size()));
    assert(t.log.next==Log::Capacity-RawFlight::Reserve-1);assert(!RawFlight::append(t.log,17,1,1,S::Ranges,r.data(),1600));
    Trial f;f.start();f.check(3,0x11);f.ack(false);f.tick();f.check(3,0x10,0);f.response(3,0x10,r);f.check(8,7);f.response(8,7,Bytes(72));
    f.check(8,8);f.ack();f.tick(5000);assert(f.replies.back().result==S::Timeout);f.tick(400000);assert(f.tx==cas(6,1,{1,0,255,255}));
    puts("Full CASIC brackets: max-size frames, CRC, ack order, guarded fragments, space reserve, cooldown, receiver reset and ephemeris fallback passed.");
}
