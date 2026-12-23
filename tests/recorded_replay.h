// SPDX-License-Identifier: GPL-3.0-only
// Host counterpart of saved::pump. All values entering the model pass through
// the badge input decoder. Reference positions travel on a separate pipe.
#pragma once
namespace recorded_replay {
using history::Input;
enum Omit {Local=1,Phone=2,Provider=4,Range=8,Rate=16,Sky=32,Count=64,Velocity=128,Queue=256,
           Track=512,Motion=1024,Mirror=2048,GraphCodes=4096,WideGPS=8192,Accel=16384,
           PriorBoarding=32768,Rolling=65536,Bearing=131072,ReverseBearing=262144,Flip=524288,Neutral=1048576,NoRolling=2097152};
struct Delivery {unsigned row;uint32_t at;ridebook::TurnObservation turn;float vibration=NAN,horizontal=NAN,rolling=0;};
struct Test {const char* name;unsigned omit,vectorArm=0;const ridebook::DarwinPrior* prior=nullptr;};
static constexpr Test cases[]={{"all",0},{"no-badge",Local},{"no-phone",Phone},{"no-network",Provider},
    {"no-ranges",Range},{"no-rate",Rate},{"no-shadows",Sky},{"no-counts",Count},{"no-rf",Sky|Count}};
static constexpr Test options[]={{"no-velocity",Velocity},{"no-queue",Queue},{"graph-only",Track},
    {"turns",Motion},{"reverse-turns",Motion|Mirror},{"no-graph-ranges",GraphCodes},{"wide-gps",WideGPS},
    {"no-rolling",NoRolling},{"rolling",Rolling},{"inverse",Rolling|Flip},{"motion-neutral",Rolling|Neutral}};
struct Reference {unsigned row,leg;assist_timing::Target label;};
// This sink reads the same queue as the SD writer. Only input rows
// from the original ride can reach history::Inputs.
struct AuditOutput {
    RouteAudit log;
    FlightRow buffer[RouteAudit::Slots];
    FILE* file=nullptr;
    inline static uint32_t now=0;
    bool diagnostic(FlightRow r){
        assert(r.audit());
        r.crc=ridebook::record_crc((uint8_t*)&r,offsetof(FlightRow,crc));
        assert(fwrite(&r,sizeof r,1,file)==1);
        return true;
    }
};
struct Replay {
    unsigned omit;
    AuditOutput* journal=nullptr;
    uint32_t last=0,delivered=0;
    phone::SurveyBuffer phoneSky{};
    velocity_trial::Pairs pairs[2]{};
    unsigned vectorArm=0;
    unsigned surveys=0;
    const std::vector<Delivery>* motion=nullptr;
    bool started=false;
    const assist_timing::DiscoveryTrial* discovery=nullptr;
    const ridebook::RouteWeight::Stump* model=nullptr;
    unsigned trees=0;
    // Keep the search audit separate from the forecast inputs. A later
    // service choice can label earlier rows only in the analysis pass.
    void trace(const Input& e,uint64_t readBytes)const{
        auto& j=*binding::cardRide;auto& p=j.passage;
        if(e.kind!=Input::Rider && (e.kind!=Input::Fix || j.manual || j.connection.active))return;
        printf("Search %s %u %u %u %d %u %u %u %u %u %u %u %llu\n",discovery->name,e.when,e.utc,unsigned(e.kind),e.speed,
               unsigned(e.flags),unsigned(j.manual),unsigned(j.connection.active),j.visits(),
               j.page.total,p.branches(),j.page.skipped,(unsigned long long)readBytes);
        if(j.visits() && p.competing())for(unsigned i=0;i<p.branches();++i)
            printf("StationMass %s %u %u %d %.9g %.9g\n",discovery->name,e.when,p.generation(),
                   p.branch(i).trip.selected.run,p.probability(i),p.localGiven(i));
        for(unsigned i=0;i<j.page.n;++i){
            auto& t=j.page.trains[i];unsigned slot=0;
            for(unsigned k=0;k<p.branches();++k)if(ridebook::sameRun(p.branch(k).trip.selected,t.key()))slot=k+1;
            printf("Candidate %s %u %u %d %u %u %d %d %u %lld %lld %lld %s | %s | %s | %s | %s\n",
                   discovery->name,e.when,i,t.key().run,t.key().date,slot,t.match.score,t.match.at.delta,t.match.at.seq,
                   (long long)t.from.utc,(long long)t.departure,(long long)t.next.utc,
                   t.label,t.from.name,t.here.name,t.next.name,t.to.name);
        }
    }
    unsigned local=0,phoneFix=0,network=0,reports=0,directions=0,groups=0,used=0,choices=0,unresolved=0;
    unsigned timedBlocks=0,graphBlocks=0,received=0;
    void work(uint32_t now){
        if(binding::cardRide->connection.active)return;
        // A raw burst can arrive before the first forecast. Configure
        // the same departure clock before conditioning and before display.
        if(discovery)discovery->configureFan();
        assist_timing::settle(now);
    }
    void fix(const Input& e){
        using namespace binding;
        bool phone=e.flags&64;
        if(omit&(phone?Phone:Local))return;
        NavFix f;
        if(e.phoneRadius){
            f.lat=e.y*1e-7;f.lon=e.x*1e-7;f.sigma=ridebook::PositionNoise::android(e.phoneRadius);
        }else{
            field::V p{float(e.x),float(e.y)};
            f.lat=RailChart::latitude(p);f.lon=RailChart::longitude(p);f.sigma=e.sigma;
        }
        if(omit&WideGPS)f.sigma*=2;
        f.hasPrecision=true;f.utc=e.tod;f.unixSeconds=e.utc;
        f.hasSpeed=e.speed>=0 && !(omit&Velocity);f.hasCourse=e.course>=0 && !(omit&Velocity);
        if(!(omit&Velocity))f.uncertainty=e.uncertainty;
        if(f.hasSpeed)f.speed=e.speed*.1f;
        if(f.hasCourse)f.course=e.course;
        auto raw=book.project(f.lon,f.lat);uint32_t at=e.when-e.age;
        auto r=rideReading(f,at,raw,{},-1);r.fromPhone=phone;
        if(f.hasCourse){auto a=e.course*.01745329252f;r.course={sinf(a),cosf(a)};}
        bool newest=!hasFix || int32_t(at-last)>0;
        if(newest || !phone){receiverCentre=raw;last=at;hasFix=true;}
        pairs[phone].observe(cardRide->passage,at,r.course.x,r.course.y,f.hasSpeed?f.speed:NAN,vectorArm);
        cardObserve(r,false,phone && (!newest || (e.flags&1)),e.when);
        ++(phone?phoneFix:local);work(e.when);
    }
    void feed(const Input& e,FlashSkyline& scan,CardSkyline& sky){
        using namespace binding;
        auto& j=*cardRide;auto& path=j.passage;
        delivered=e.when;started=true;
        switch(e.kind){
        case Input::Fix:fix(e);break;
        case Input::Rider:
            for(auto& p:pairs)p.reset();
            if(e.flags&64){if(j.connection.active!=!(e.flags&32))j.changeMode(e.when);}
            else if(e.flags&32)j.select(CardJourney::ChangeRow,e.when);
            else if(e.flags&1){
                bool partial=false;
                atlas.beginFrame();
                if(!RecordedChoice::apply(j,atlas.rideFiles(),e,partial) || partial)++unresolved;
                end();++choices;
            }
            work(e.when);break;
        case Input::Wake:if(e.age<INT32_MAX)j.gap();break;
        case Input::Rolling:
            // An external sensor replay replaces the recorded delivery.
            if(!(omit&(NoRolling|Rolling|Motion|Accel))){
                if(discovery)discovery->configureFan();
                received+=e.rolling.count-e.rolling.first;
                unsigned n=__builtin_popcount(cardRolling(e.rolling));
                (timedPath()?timedBlocks:graphBlocks)+=n;
            }
            break;
        case Input::Provider:if(!(omit&Provider))network+=cardProvider(e.provider,e.when);break;
        case Input::Channel:
            if(!(omit&Range) && j.currentLeg(e.channel.at) && j.ranges.take(e.channel)){
                ++groups;used+=j.useRange();work(e.when);
            }
            break;
        case Input::Radio:{
            if(j.connection.active || (omit&(Sky|Count))==(Sky|Count))break;
            ridebook::RadioNoise tune;
            // Keep the survey clock for the direction likelihood in the
            // counts ablation. Change only the count likelihood power.
            if(omit&Count)tune.power=0;
            auto& rf=e.rf;
            auto open=automaticRailMass()*path.openTrack(e.when,tune);
            if(j.radio.sample(e.when,0,rf.systems,rf.listed==255?-1:rf.listed,rf.signal,
                              rf.good,rf.quality,rf.glo,tune,open)){++reports;j.condition(e.when);}
            break;
        }
        case Input::Survey:
        case Input::Directions:{
            bool phone=e.kind==Input::Survey;
            if(phone){
                if(!phoneSky.take(e.survey))break;
                ++surveys;
                if(!timedPath() || (omit&(Sky|Count))==(Sky|Count))break;
                auto& fusion=j.ranges.filter;
                if(omit&Count)fusion.reception.power=0;
                if(fusion.survey(path,phoneSky.sky,j.phoneRadio,automaticRailMass()))j.refreshWinner();
                if(!phoneSky.terrain())break;
            }
            auto at=phone?phoneSky.sky.at:e.tod;
            auto& rf=phone?j.phoneRadio:j.radio;
            if((omit&Sky) || !timedPath() || (!phone && hasFix && int32_t(at-last)<12000) ||
               !rf.available(at))break;
            auto files=atlas.rideFiles();
            if(!files.refs || !files.refs->sky.bytes)break;
            scan.reset();scan.missingPower=phone?j.ranges.filter.missingPower:0;
            if(phone){
                auto& s=phoneSky.sky;
                for(unsigned i=0;i<s.n;++i){auto r=s.rays[i];scan.add(2*r.az,r.el,r.cn);}
            }else e.channels.each([&](unsigned a,unsigned b,unsigned c){scan.add(a,b,c);});
            if(!scan.n)break;
            atlas.beginFrame();
            if(sky.condition(path,rf,scan,at,files,[&](){return e.when;},[]{return false;})){
                ++directions;j.refreshWinner();
            }
            end();break;
        }
        case Input::Clock:break;
        case Input::Kinds:assert(false);
        }
    }
    void run(const Test& test,const std::vector<FlightRow>& rows,const std::vector<Reference>& refs){
        using namespace binding;
        cardRide.reset();cardNet.reset();hasFix=awayFromGraph=awayFromTable=false;receiverCentre={};
        assert(allocateJourney());auto& j=*cardRide;j.bind(atlas.timetableId());
        if(journal)j.passage.audit=&journal->log;
        j.passage.progressPrior(test.prior);
        if(discovery)discovery->apply(j);
        if(omit&PriorBoarding)assist_timing::priorBoarding(j);
        if(trees)j.routeWeight(model,trees);
        if(omit&Rate)j.ranges.filter.panel.noise.ratePower=0;
        if(omit&GraphCodes)j.ranges.filter.graphPower=0;
        vectorArm=test.vectorArm;
        if(vectorArm)for(bool phone:{false,true})velocity_trial::setCourse(j.passage,phone,vectorArm);
        history::Inputs decoder;FlashSkyline scan;CardSkyline sky;
        auto label=refs.begin();
        CardTurn filter;unsigned sent=0,turns[6]={},trackSamples=0;
        auto graph=[&](MapEstimate& e,ridebook::PositionDensity& law,uint32_t now){
            if(!(omit&Track) || j.connection.active){assist_timing::snapshot(e,law,now);return;}
            // Inspect the parallel, undated rail and walking law, while
            // retaining choice boundaries and every receiver update.
            if(cardNet){
                cardNet->departureNoise(discovery->departure);
                cardNet->episodeNoise(discovery->episodes);
                j.rollGraph(*cardNet);
                e.network(law,*cardNet,now*.001f,"card-track");
            }
            j.connection.position(e,law,now,cardNet?cardNet->modeMass(false):1,cardNet?cardNet->modeMass(true):0);
        };
        for(unsigned i=0;i<rows.size();++i){
            auto& row=rows[i];
            if(journal){journal->log.drain(*journal);AuditOutput::now=row.ms;}
            while(motion && sent<motion->size() && (*motion)[sent].row==i){
                auto d=(*motion)[sent++];
                if(!j.currentLeg(d.turn.start) || j.connection.active){++turns[5];continue;}
                if(omit&Mirror)d.turn.rightDeg=-d.turn.rightDeg;
                if((omit&Accel) && !timedPath()){
                    if(discovery)discovery->configureFan();
                    auto result=assist_timing::MotionTrial::track({d.turn,d.vibration,d.horizontal});
                    ++turns[result];
                    if(result==CardTurn::Applied)++trackSamples;
                }else{
                    float score=omit&Neutral?0.f:omit&Flip?-d.rolling:d.rolling;
                    auto result=omit&Rolling?filter.motion(j.passage,d.turn,score,omit&Motion):
                        omit&Accel?filter.activity(j.passage,{d.turn,d.vibration,d.horizontal}):
                        filter.observe(j.passage,d.turn);
                    ++turns[result];
                    if(result==CardTurn::Applied)j.refreshWinner();
                }
            }
            if(label!=refs.end() && label->row==i){
                assert(row.kind==FlightRow::Forecast);
                MapEstimate e;ridebook::PositionDensity law;
                if(discovery)discovery->configureFan();
                if(!started || int32_t(row.ms-delivered)>=0)graph(e,law,row.ms);
                if(discovery && cardNet && e.axes.graph==cardNet.get() && !timedPath()){
                    auto s=cardNet->observedStand();
                    printf("WaitClock %s %u %lld %.2f %.6f\n",test.name,row.ms,(long long)label->label.utc,
                           s,discovery->departure.moving(120,s));
                }
                if(discovery && discovery->traceSupport){
                    assist_timing::support(e,label->leg,label->label.utc);
                    assist_timing::gapTrace(e,label->leg,label->label);
                }
                if(discovery)printf("State %s %u %lld %u %u %u %u %u %u %u %.6f %.6f %s\n",test.name,row.ms,
                    (long long)label->label.utc,unsigned(j.manual),unsigned(j.connection.active),j.visits(),j.page.total,
                    j.passage.branches(),unsigned(j.passage.incomplete()),unsigned(e.speedKnown),
                    j.passage.localProbability(),automaticRailMass(),e.source?e.source:"-");
                printf("Recorded %s %u %lld %lld",test.name,label->leg,(long long)label->label.utc,
                       hasFix?(long long)uint32_t(row.ms-last):-1LL);
                assist_timing::score(e,label->label,-1);++label;
            }
            if(row.kind==5){filter={};j.reset();if(cardNet)cardNet->reset();for(auto& p:pairs)p.reset();continue;}
            Input e;if(decoder.read(row,e)){
                auto before=atlas.readBytes;
                feed(e,scan,sky);
                if(discovery)trace(e,atlas.readBytes-before);
            }
        }
        if(journal)journal->log.drain(*journal);
        if(motion){
            assert(sent==motion->size());
            fprintf(stderr,"%s: %s=%u applied=%u no_path=%u anchor=%u overlap=%u invalid=%u transfer=%u graph_applied=%u\n",
                    test.name,omit&Rolling?"blocks":"turns",sent,turns[0],turns[1],turns[2],turns[3],turns[4],turns[5],trackSamples);
        }
        if(received)fprintf(stderr,"%s: motion blocks=%u immediate_timed=%u immediate_graph=%u\n",
                            test.name,received,timedBlocks,graphBlocks);
        assert(label==refs.end());
        if(vectorArm==velocity_trial::Bends)fprintf(stderr,"Bend pairs: badge=%u (unavailable %u), phone=%u (unavailable %u)\n",
                                pairs[0].applied,pairs[0].unavailable,pairs[1].applied,pairs[1].unavailable);
        fprintf(stderr,"%s: badge=%u phone=%u network=%u ranges=%u immediate=%u surveys=%u phone_skies=%u panels=%u choices=%u unresolved=%u graph_epochs=%u graph_passes=%u\n",
            test.name,local,phoneFix,network,groups,used,reports,surveys,directions,choices,unresolved,
            j.ranges.graphEpochs,j.ranges.graphPasses);
    }
};
static int run(const char* path,bool vectors=false,bool darwin=false,bool discovery=false,const char* weights=nullptr,
               const char* traceFile=nullptr,bool wide=false,
               assist_timing::Campaign campaign=assist_timing::Campaign::Standard,const char* masks=nullptr){
    std::ifstream input(path,std::ios::binary);assert(input);
    std::vector<FlightRow> rows;
    FlightRow r;unsigned present=0;
    while(input.read(reinterpret_cast<char*>(&r),sizeof r)){
        assert(r.tag==0x31474c52 && ridebook::record_crc((uint8_t*)&r,sizeof(r)-4)==r.crc);
        assert(rows.empty() || r.boot==rows[0].boot);
        if(r.kind==1){
            present|=r.flags&64?Phone:Local;
            present|=WideGPS;
            if(r.speed>=0 || r.course>=0)present|=Velocity;
        }
        if(r.kind==FlightRow::Provider)present|=Provider;
        if(r.kind==FlightRow::Rolling)present|=NoRolling;
        if(r.kind==FlightRow::Codes && r.flags==1)present|=Range|Rate|GraphCodes;
        if(r.kind==2)present|=Count;
        if(r.kind==16)present|=Sky;
        if(r.kind==FlightRow::PhoneSky){present|=Count;if(r.flags&2)present|=Sky;}
        rows.push_back(r);
    }
    assert(input.eof() && !input.gcount() && !rows.empty());
    std::vector<Reference> refs;
    Reference ref{};
    while(std::cin>>ref.row){
        auto& t=ref.label;
        assert(std::cin>>ref.leg>>t.utc>>t.xy.x>>t.xy.y>>t.sigma);
        assert(ref.row<rows.size() && (refs.empty() || refs.back().row<ref.row) && t.sigma>0);
        refs.push_back(ref);
    }
    assert(std::cin.eof());
    atlas.beginFrame();assert(atlas.open(dem));end();
    binding::sdOnly=binding::replay.running=true;binding::view=View::Rail;
    if(traceFile){
        static AuditOutput output;
        output.file=std::fopen(traceFile,"wbx");assert(output.file);
        auto& log=output.log;log.boot=rows.front().boot;log.buffer=output.buffer;
        log.clock=[](){return AuditOutput::now;};
        for(bool audit:{false,true}){
            const char* name=audit?(wide?"adaptive":"neutral"):"all";
            assist_timing::DiscoveryTrial trial{name,{0,0},1,ridebook::departureTrial(),audit && wide?CardPassage::Limit:2u};
            Replay replay{0};replay.discovery=&trial;
            if(audit)replay.journal=&output;
            replay.run({name,0},rows,refs);
        }
        assert(!fclose(output.file) && !log.lost && !log.pending);
        fprintf(stderr,"Route journal: rows=%u peak=%u searches=%u windows=%u changes=%u\n",
                log.serial,log.peak,log.queries,log.loads,log.changes);
        return 0;
    }
    using assist_timing::Campaign;
    if(campaign==Campaign::Gaps){
        for(auto& gap:assist_timing::gaps){
            Replay replay{0};replay.discovery=&gap.trial;
            replay.run({gap.trial.name,0,0,gap.prior},rows,refs);
        }
        return 0;
    }
    if(campaign==Campaign::Regimes){
        for(auto& test:assist_timing::regimes()){
            Replay replay{0};replay.discovery=&test;
            replay.run({test.name,0},rows,refs);
        }
        return 0;
    }
    if(campaign==Campaign::Reference){
        auto test=assist_timing::production("all");test.serviceDiagnostics=false;test.traceSupport=true;
        Replay replay{0};replay.discovery=&test;
        replay.run({"all",0},rows,refs);
        return 0;
    }
    if(campaign==Campaign::FieldReplay){
        std::vector<Delivery> motion;
        auto activity=std::getenv("LILY_FIELD_ACTIVITY");
        auto turns=std::getenv("LILY_FIELD_MOTION"),rolling=std::getenv("LILY_FIELD_ROLLING");
        if(bool(activity)+bool(turns)+bool(rolling)>1)return 2;
        if(auto file=activity?activity:rolling?rolling:turns){
            std::ifstream in(file);assert(in);
            Delivery d{};auto& m=d.turn;
            char source=0;
            while(in>>d.row){
                if(rolling){
                    char kind;assert((in>>kind) && (kind=='R' || kind=='S') && (!source || kind==source));
                    source=kind;
                    assert((in>>d.rolling) && fabsf(d.rolling)<=1);
                }
                assert(in>>d.at>>m.start>>m.end>>m.rightDeg>>m.tiltDeg>>m.accelRms>>m.gapS);
                if(m.accelRms<0)m.accelRms=NAN;
                if(activity){
                    assert(in>>d.vibration>>d.horizontal);
                    if(d.vibration<0)d.vibration=NAN;
                    if(d.horizontal<0)d.horizontal=NAN;
                }
                assert(m.valid() && d.row<rows.size() && int32_t(rows[d.row].ms-d.at)>=0 &&
                       int32_t(d.at-m.end)>=0 && (motion.empty() || (motion.back().row<=d.row &&
                       int32_t(d.at-motion.back().at)>=0)));
                motion.push_back(d);
            }
            assert(in.eof() && !motion.empty());
            if(rolling)present|=Rolling|Flip|Neutral;
            if(activity)present|=Accel;
            else if(source!='S')present|=Motion|Mirror;
        }
        present|=Queue|Track|PriorBoarding;
        if(present&Velocity)present|=Bearing|ReverseBearing;
        std::vector<std::string> arms{"all"};
        auto lookup=[](const std::string& token){
            for(auto t:cases)if(token==t.name)return t.omit;
            for(auto t:options)if(token==t.name)return t.omit;
            if(token=="accelerometer")return unsigned(Accel);
            if(token=="prior-boarding")return unsigned(PriorBoarding);
            if(token=="bearing")return unsigned(Bearing);
            if(token=="reverse-bearing")return unsigned(ReverseBearing);
            return 0u;
        };
        if(masks){
            std::string list=masks;
            if(list.empty() || list.back()==',')return 2;
            for(size_t p=0,q;p<list.size();p=q+1){
                q=list.find(',',p);auto arm=list.substr(p,q-p);
                if(arm.empty() || arm.back()=='+' || std::find(arms.begin(),arms.end(),arm)!=arms.end())return 2;
                arms.push_back(arm);if(q==std::string::npos)break;
            }
        }else{
            auto add=[&](Test t){if(t.omit && (t.omit&present)==t.omit)arms.emplace_back(t.name);};
            for(auto t:cases)add(t);
            for(auto t:options)if(t.omit!=WideGPS)add(t);
            if(activity)arms.emplace_back("accelerometer");
            if(rolling && (present&Motion)){
                arms.emplace_back("rolling+turns");arms.emplace_back("rolling+reverse-turns");
            }
        }
        for(auto& arm:arms){
            unsigned bits=0;
            if(arm!="all")for(size_t p=0,q;p<arm.size();p=q+1){
                q=arm.find('+',p);unsigned b=lookup(arm.substr(p,q-p));
                if(!b || (bits&b) || (b&present)!=b){
                    fprintf(stderr,"Unknown, repeated or unavailable input in %s\n",arm.c_str());return 2;
                }
                bits|=b;if(q==std::string::npos)break;
            }
            auto trial=assist_timing::production(arm.c_str());
            if(bits&Queue){trial.disruption={};trial.pace={};}
            Replay replay{bits};replay.discovery=&trial;
            if((bits&Neutral) && bits!=(Rolling|Neutral))return 2;
            if(bits&(Motion|Accel|Rolling))replay.motion=&motion;
            if((bits&(Bearing|ReverseBearing)) && ((bits&Velocity) || (bits&Bearing && bits&ReverseBearing)))return 2;
            unsigned direction=bits&Bearing?velocity_trial::Course:bits&ReverseBearing?velocity_trial::Opposite:velocity_trial::Field;
            replay.run({trial.name,bits,direction},rows,refs);
        }
        return 0;
    }
    if(campaign==Campaign::Disruption || campaign==Campaign::Pace){
        for(auto& trial:campaign==Campaign::Pace?assist_timing::shared:assist_timing::interruptions){
            Replay replay{0};replay.discovery=&trial;
            replay.run({trial.name,0},rows,refs);
        }
        return 0;
    }
    if(wide){
        for(float power:{0.f,1.f,.5f,.25f}){
            const char* name=power==0?"all":power==1?"adaptive":power==.5f?"half":"quarter";
            assist_timing::DiscoveryTrial trial{name,{0,0},1,ridebook::departureTrial(),
                                              power?CardPassage::Limit:2u,false,power?power:1.f};
            Replay replay{0};replay.discovery=&trial;
            replay.run({name,0},rows,refs);
        }
        return 0;
    }
    if(weights){
        using Gate=ridebook::RouteWeight;
        auto raw=data(weights);
        Gate::Stump model[Gate::Limit];
        assert(raw.size()>=4 && !memcmp(raw.data(),"RP01",4));
        size_t bytes=raw.size()-4;
        assert(bytes<=sizeof model && bytes%sizeof(model[0])==0);
        std::memcpy(model,raw.data()+4,bytes);
        for(unsigned i=0;i<3;++i){
            Replay trial{0};trial.discovery=&assist_timing::searches[0];
            if(i==1){trial.model=model;trial.trees=bytes/sizeof(model[0]);}
            trial.run({i==0?"all":i==1?"tree":"neutral",0},rows,refs);
        }
        return 0;
    }
    if(discovery){
        for(auto& search:assist_timing::searches){
            Replay trial{0};trial.discovery=&search;trial.run({search.name,0},rows,refs);
        }
        return 0;
    }
    if(darwin){
        for(unsigned i=0;i<std::size(timing_trial::arms);++i){
            auto& arm=timing_trial::arms[i];
            Replay{0}.run({i?arm.name:"all",0,0,i?&arm.model:nullptr},rows,refs);
        }
        return 0;
    }
    if(vectors){
        constexpr const char* names[]={"all","course","strong","opposite","bends","mirror","neutral"};
        static_assert(std::size(names)==velocity_trial::Count);
        for(unsigned i=0;i<std::size(names);++i)Replay{0}.run({names[i],0,i},rows,refs);
        return 0;
    }
    for(auto& test:cases){
        if(test.omit && (refs.empty() || (test.omit&present)!=test.omit))continue;
        Replay{test.omit}.run(test,rows,refs);
    }
    return 0;
}
}
