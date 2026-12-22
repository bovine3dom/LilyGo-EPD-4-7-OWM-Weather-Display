// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/phone_assist.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace badge::phone;

// Feed the same requests to Sidecar's Java codec, then check its replies.
static void exchange(Request request,bool verify){
    uint8_t bytes[22]{};
    unsigned n=request.read(bytes,false);
    if(!verify){
        std::putchar(n);assert(std::fwrite(bytes,1,n,stdout)==n);
        if(!request.mark){
            uint8_t repeat[22]{};
            assert(n==8 && request.read(repeat,true)==9 && !std::memcmp(bytes,repeat,n));
            assert(repeat[8]==4);std::putchar(repeat[8]);
        }else assert(n==20 && bytes[3]==20 && !bytes[2]);
        return;
    }
    unsigned length=std::getchar();
    assert(length==(request.mark?5u:16u) && std::fread(bytes,1,length,stdin)==length);
    Reply reply;
    auto old=request;old.nightReady=false;old.mark=nullptr;
    assert(!reply.take(old,bytes,length,123));
    bytes[1]^=1;assert(!reply.take(request,bytes,length,123));bytes[1]^=1;
    assert(reply.take(request,bytes,length,123) && reply.complete && !reply.position());
    assert(reply.night==request.nightReady && !reply.take(request,bytes,length,124));
    if(request.nightReady){
        Reply ordinary;
        assert(ordinary.take(request,bytes,15,125) && !ordinary.night);
        assert(ordinary.utcMs==reply.utcMs);
    }
}

static void plan(bool wire,bool verify){
    NightRun run;
    uint32_t now=0xfff00000,nonce=0xfedcba01;
    Request sync{Sync,nonce};sync.nightReady=true;
    if(wire)exchange(sync,verify);
    assert(run.due(now)==NightRun::Wait);
    run.start(now,nonce);
    assert(run.due(now+NightRun::Settle-1)==NightRun::Wait);
    now+=NightRun::Settle;
    for(unsigned i=0;i<=6;++i){
        assert(run.due(now)==NightRun::Seal);
        assert(!run.seal(now,-1));
        assert(run.seal(now,1400-70*i) && !run.seal(now,1400));
        assert(run.result.valid() && run.result.count==i);
        auto mark=run.result.mark();
        assert(mark.index==i && mark.run==nonce && mark.remaining==1400-70*i);
        assert(run.due(now)==NightRun::Send);
        Request req{Sync,nonce+1+i};req.mark=&mark;
        if(wire)exchange(req,verify);
        run.delivered(now+1000,true,0,1000);
        if(i==6)break;
        for(unsigned j=0;j<=NightRun::Phase;j+=5000){
            run.sample(now+j,-100);
            if(run.due(now+j)==NightRun::Poll){
                assert(j>=30000 && j<=NightRun::Phase-30000);
                run.delivered(now+j+2000,true,20,2000);
            }
        }
        const auto& row=run.result.rows[i];
        unsigned expected[]={0,20,40,40,20,0};
        assert(row.polls==expected[i] && row.replies==row.polls && row.withMotion==row.polls);
        assert(row.radioMs==expected[i]*2000 && row.blocks==expected[i]*20);
        assert(row.twiceMaMs==200ull*NightRun::Phase && row.sampled==NightRun::Phase);
        now+=NightRun::Phase;
    }
    assert(run.due(now)==NightRun::Finish && !run.measuring());
    if(verify)assert(std::getchar()==EOF);
}

int main(int argc,char** argv){
    plan(argc>1,argc>1 && std::strcmp(argv[1],"verify")==0);
    NightRun run;run.start(0,123);
    uint32_t now=NightRun::Settle;
    assert(run.seal(now,1400));
    run.delivered(now,false,0,1000);
    assert(run.due(now+19999)==NightRun::Wait && run.due(now+20000)==NightRun::Send);
    run.delivered(now+20000,true,0,1000);
    assert(!run.misses && !run.pending && !run.result.rows[0].polls);
    run.sample(now,-100);run.sample(now+15000,-100);run.sample(now+20000,-102);
    assert(run.result.rows[0].sampled==5000 && run.result.rows[0].twiceMaMs==1010000);
    now+=NightRun::Phase;
    assert(run.seal(now,1330));run.delivered(now,true,0,1000);
    for(unsigned i=0;i<3;i++){
        now+=120000;assert(run.due(now)==NightRun::Poll);run.delivered(now,false,0,12000);
    }
    assert(run.due(now)==NightRun::Abort && run.result.count==1);
    assert(run.result.mark().remaining==1330 && !run.result.mark().polls);
    run.start(now,321);
    assert(run.due(now+NightRun::Phase)==NightRun::Abort);
}
