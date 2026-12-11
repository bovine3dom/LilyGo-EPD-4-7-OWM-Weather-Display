// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/trial_journal.h"
#include "../firmware/atlas_pro/src/trial_map.h"
#include "../firmware/atlas_pro/src/trial_schedule.h"
#include "portrait_preview.h"
#include <cassert>
#include <map>
#include <string>
#include <vector>
#include <iostream>
using namespace badge;
namespace t=badge::trial;
struct Flash {
    std::map<std::string,t::Stage> rows;
    bool get(const char* key,t::Stage& s){
        auto it=rows.find(key);if(it==rows.end())return false;s=it->second;return s.valid();
    }
};
static void script(){
    t::Run run;t::Head head;head.id=71;uint32_t now=UINT32_MAX-9000;run.start(now,head.id);
    Flash store;t::Result restored;
    for(unsigned i=0;i<t::Steps;++i){
        auto& row=run.result.rows[i];char key[8];t::stageKey(key,i);t::Stage page;page.id=head.id;page.index=i;
        assert(run.step==i);run.enter(now);auto previous=store;
        for(unsigned k=0;k<=60;k+=5){
            t::Sample s{now+k*1000,4000,-125,{50*k,5*k,0,0,0}};
            run.sample(s);page.add(k*1000,s);page.record(row);store.rows[key]=page;
            assert(t::recover(store,head,restored)==i); // power loss after every checkpoint: repeat this minute
            assert(t::recover(previous,head,restored)==i);previous=store;
        }
        assert(row.ms==45000 && row.mw()==500 && row.work.frames==2250);
        assert(page.n==13 && page.raw[12].age==60000 && page.raw[12].ma()==-125 && page.raw[12].mv()==4000 && page.raw[12].frames()==(3000%512));
        page.sealed=1;store.rows[key]=page;
        assert(t::recover(store,head,restored)==i+1);
        assert(run.advance(now+60000)==(i+1==t::Steps?t::Run::Done:t::Run::Next));
        now+=60001;
    }
    assert(run.result.valid() && restored.valid() && restored.mean(t::Near10)==500 && !run.active);
    auto last=t::Last::from(restored);assert(last.valid());t::Result recovered;last.expand(recovered);assert(recovered.valid() && recovered.mean(t::Near10)==500);
    auto stale=head;++stale.id;assert(!t::recover(store,stale,restored));
    store.rows["p03"].index++;assert(t::recover(store,head,restored)==3);
    t::SleepResult sleep{t::SleepTag,1,t::SleepMs,1200,1194};
    assert(sleep.valid() && sleep.tenthsMa()==40);sleep.after=1199;assert(sleep.tenthsMa()<0);
    sleep.ms=59999;assert(!sleep.valid());
    t::Run bad;bad.start(0,1);bad.sample({15000,4000,-100,{}});bad.sample({20000,4000,200,{}});
    bad.sample({25000,4000,-100,{}});bad.sample({35000,4000,-100,{}});bad.sample({40000,4000,-100,{0,0,1,0,0}});
    assert(!bad.result.rows[0].ms && bad.advance(60000)==t::Run::Short);
    bad.start(8,2);bad.result.rows[0].skipped=-104;assert(bad.advance(9)==t::Run::Next && !bad.result.rows[0].ms);
}
int main(int argc,char** argv){
    assert(argc>=3);script();Book book;assert(book.begin());std::ifstream f(argv[1],std::ios::binary);
    std::vector<uint8_t> blob{std::istreambuf_iterator<char>(f),{}};SwissGraph graph;assert(graph.begin(blob.data(),blob.size()));
    std::vector<uint8_t> base(field::Plane),frame(field::Plane);CardInk ink{base.data(),{}};
    unsigned fi=0;for(auto tag:{"FONT","F024","F032"})ink.faces[fi++].ascii=book.diagnostic(tag).p;
    struct Counts{unsigned base=0,paint=0;};Counts counts[t::Steps]{};
    std::ifstream year(argv[2],std::ios::binary);std::vector<uint8_t> calendar{std::istreambuf_iterator<char>(year),{}};
    TrialSchedule matcher;assert(matcher.start(calendar.data(),calendar.size()));unsigned queries=0,examined=0;
    for(unsigned ms=0;ms<t::Minute;ms+=40){int n=matcher.lookup(book,ms);if(n>=0){++queries;examined+=n;}}
    assert(queries==60 && examined>0);matcher.stop();assert(matcher.lookup(book,62000)<0);
    TrialMap map;t::Stage filterWork;unsigned delivered=0,predictions=0;for(unsigned i=0;i<t::Steps;++i){
        auto load=t::Plan[i];for(unsigned ms=0;ms<t::Minute;ms+=20){
            auto v=map.update(book,graph,ink,frame.data(),i,ms,[]{return 0u;});
            delivered+=v.fix;if(v.projection){++predictions;filterWork.consume(v.projection);}counts[i].base+=v.base;counts[i].paint+=v.paint;
            auto p=map.page.pixel(map.predicted.p);assert(p.x>16 && p.x<524 && p.y>16 && p.y<824);
            assert(!map.update(book,graph,ink,frame.data(),i,ms+1,[]{return 0u;}).paint);
            if(i==18 && ms==30000 && argc==4)preview::save(frame.data(),argv[3],"battery-replay");
        }
        assert(counts[i].base==(load==t::Pan || load==t::PanWide?6u:1u));
        if(!t::Settings[load].submit)assert(counts[i].paint==1);
        for(unsigned j=0;j<i;++j)if(t::Plan[j]==load)assert(counts[j].paint==counts[i].paint);
    }
    assert(predictions==600 && filterWork.signature!=0);
    assert(delivered==45 && counts[33].paint>counts[19].paint && counts[34].paint<=counts[33].paint);
    assert(counts[19].paint>counts[18].paint && counts[19].paint>counts[20].paint);
    std::cout<<"Near @ 2/10 Hz paints: "<<counts[18].paint<<"/"<<counts[19].paint
             <<"; wide @ 2/10 Hz: "<<counts[21].paint<<"/"<<counts[20].paint<<"; 25 Hz near/wide: "<<counts[33].paint<<"/"<<counts[34].paint<<"; "<<t::Steps<<" stages, "<<queries<<" timetable searches, and checkpoint recovery passed.\n";
}
