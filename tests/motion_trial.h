// SPDX-License-Identifier: GPL-3.0-only
// Included in assist_timing. This schedule knows the planned radio windows
// and the predicted service clocks. Neither GPS targets nor the availability
// of accelerometer samples can influence its decision to request a burst.
#pragma once
struct MotionTrial {
    enum Mode {Control,Search,Extra,Continuous,Placebo,Unordered,Only};
    static constexpr const char* arms[]={"all","in-search","one-burst","continuous-imu","burst-control","arrival-order","probe-only"};
    static constexpr Time Length=9000,Review=30000,Interval=600000,SearchMs=15000;
    unsigned mode;
    const Data& data;
    Time search,review,close=0,until,first;
    size_t index=0;
    unsigned searches=0,probes=0,offered=0,applied=0,local=0,invalid=0,skipped=0;
    CardTurn filter;
    ridebook::ActivityNoise noise;
    MotionTrial(unsigned arm,const Data& d,Time from,Time start,Time end):mode(arm),data(d),search(start+SearchMs),
        review(search+Review),until(end),first(from){
        while(index<d.motion.size() && d.motion[index].start<from)++index;
    }
    float opportunity(Time at){
        // Between-cell variance of the probability of movement. A broad
        // speed error within one cell offers little discrimination. A split
        // between a platform and a running train can approach one.
        auto& p=binding::cardRide->passage;
        float m=0,q=0,w=0;
        for(unsigned k=0;k<p.branches();++k){
            auto& b=p.branch(k);auto state=b.query(uint32_t(at));auto speeds=b.fusion.velocities();
            if(!state.valid() || !speeds)continue;
            auto& d=*state.density;
            for(unsigned j=0;j<d.n;++j){
                auto& row=d.paths[j];float mass=p.probability(k)*row.mass/d.total;
                for(int i=0;i<d.N;++i){
                    auto cell=speeds->moment(row.alternate,row.reverse?d.N-1-i:i);
                    float v=cell.mean*cell.mean,r=v/(v+noise.scale*noise.scale);
                    float a=mass*row.law.mass(i);
                    m+=a*r;q+=a*r*r;w+=a;
                }
            }
        }
        return w>0?4*std::max(0.f,q-m*m/w):0;
    }
    static CardTurn::Result track(const ridebook::CarriageSample& s,const ridebook::ActivityNoise& model={}){
        // The graph supplies speed along each road and motion rank.
        // Without an acceleration profile, only vibration is informative.
        if(!s.valid())return CardTurn::Invalid;
        auto& net=binding::cardNet;
        if(!net || !std::isfinite(s.vibration))return CardTurn::NoPath;
        auto y=model.likelihood(s);
        bool applied=net->condition(s.span.end,[&](auto,float,float,float v,const auto&,float lag){
            float memory=lag>0?(model.correlationS>0?expf(-lag/model.correlationS):0):1;
            return powf(y.ratio(v),y.weight*memory);
        });
        return applied?CardTurn::Applied:CardTurn::NoPath;
    }
    void apply(const Activity& a){
        ++offered;
        if(!a.sample.valid()){++invalid;return;}
        if(mode==Placebo)return;
        auto& j=*binding::cardRide;
        if(binding::timedPath()){
            if(filter.activity(j.passage,a.sample,noise)==CardTurn::Applied){j.refreshWinner();++applied;}
            else ++skipped;
        }else if(track(a.sample,noise)==CardTurn::Applied)++local;
        else ++skipped;
    }
    // Deliver the batch in measurement order. A fix in the middle
    // of the request can supply a new spatial anchor for the later samples.
    // The arrival-order control sends all activity ahead of that fix.
    void batch(Time at,Time span,Time through){
        while(index<data.motion.size() && data.motion[index].start<at){
            auto& a=data.motion[index];
            if(a.end>through)break;
            ++index;
            if(a.start>=at-span && a.ready<=at)apply(a);
        }
    }
    void advance(Time now,Time fix=0){
        if(mode==Continuous){
            // Batch the search itself even in the continuous lab run.
            Time through=now<search?std::min(now,search-SearchMs):fix?fix:now;
            while(index<data.motion.size() && data.motion[index].ready<=now && data.motion[index].end<=through)
                apply(data.motion[index++]);
            if(now==search && !fix){++searches;search+=Interval;}
            return;
        }
        for(;;){
            if(close){
                if(close>now)return;
                batch(close,Length,close);close=0;
            }else if((mode==Extra || mode==Placebo || mode==Only) && review+Length<=search-SearchMs && review+Length<=until){
                if(review>now)return;
                if(opportunity(review)>.25f){++probes;close=review+Length;review=search;}
                else review+=Review;
            }else{
                if(search>now)return;
                if(mode!=Only)batch(search,SearchMs,fix && mode!=Unordered?fix:search);
                if(fix)return;
                ++searches;review=search+Review;search+=Interval;
            }
        }
    }
    void report(unsigned leg,const char* name)const{
        printf("Activity %s %u %u %u %u %u %u %u %u %lld\n",name,leg,searches,probes,offered,applied,local,invalid,skipped,
            (long long)(until-first));
    }
};
