// SPDX-License-Identifier: GPL-3.0-only
// Replay only. Score changes of course instead of the absolute course.
// A GPS velocity points along travel even when a carriage reverses.
#pragma once
namespace velocity_trial {
using namespace badge::card;
using Direction=ridebook::TurnModel::Direction;
enum Arm {Field,Course,Strong,Opposite,Bends,Mirror,Neutral,Count};
static constexpr ridebook::CourseNoise courses[Bends]={{},{.35f},{.8f},{.35f,-.8f}};
static void setCourse(CardPassage& path,bool phone,unsigned arm){
    // Use the bearing likelihood once, either as an absolute course
    // or in a pair. A neutral pair preserves the field estimator.
    if(phone && arm!=Field && arm!=Neutral){
        auto tuning=path.branchNoise();
        tuning.boarding.courseWeight=arm<Bends?courses[arm].weight:0;
        path.branchNoise(tuning);
    }
    if(arm>=Bends)return;
    auto n=path.positionNoise(phone);n.course=courses[arm];path.positionNoise(phone,n);
}

struct Bend {
    float power=1;
    ridebook::CourseNoise::Law turn;
    // sin and cos of the signed change. This also handles the wrap at north.
    static Direction change(Direction a,Direction b){
        return {a.north*b.east-a.east*b.north,a.east*b.east+a.north*b.north};
    }
    template<class Chord> Direction predict(float from,float to,Chord chord)const{
        return change(chord(from-12,from+12),chord(to-12,to+12));
    }
    struct Likelihood {
        float weight;
        ridebook::CourseNoise::Law turn;
        float ratio(Direction d)const{return turn.ratio(d.east,d.north,hypotf(d.east,d.north));}
    };
    Likelihood likelihood(const ridebook::TurnObservation&)const{return {power,turn};}
};

struct Pairs {
    CardTurn filter;
    ridebook::CourseNoise::Law previous;
    uint32_t first=0,last=0;
    bool started=false;
    unsigned applied=0,unavailable=0;
    void reset(){filter={};previous={};started=false;}
    void observe(CardPassage& path,uint32_t at,float east,float north,float mps,unsigned arm,float memory=30){
        if(arm<Bends)return;
        auto next=ridebook::CourseNoise{.8f}.observe(east,north,mps);
        if(!next.weight)return;
        // The position and speed still reach the usual receiver path for
        // every arrival. Use each ordered bearing in at most one pair.
        if(started && int32_t(at-last)<=0)return;
        started=true;last=at;
        if(!previous.weight){previous=next;first=at;return;}
        auto angle=Bend::change({previous.east,previous.north},{next.east,next.north});
        // Independent wrapped Cauchy errors convolve by multiplying rho.
        // Long chords weaken continuously as the trajectory decorrelates.
        Bend model;
        model.turn={arm==Mirror?-angle.east:angle.east,angle.north,arm==Neutral?0.f:.8f,
                    previous.rho*next.rho*expf(-.001f*(at-first)/memory)};
        // Correlation also discounts closely spaced observations on this receiver.
        model.power=-expm1f(-.001f*(at-first)/6);
        previous={};
        if(filter.observe(path,{first,at},model)==CardTurn::Applied)++applied;
        else ++unavailable;
    }
};
static void check(){
    Bend model;model.turn={1,0,.8f,.7f};
    auto law=model.likelihood({});
    auto right=Bend::change({0,1},{1,0}),left=Bend::change({0,1},{-1,0});
    assert(law.ratio(right)>1 && law.ratio(left)<1 && law.ratio(left)>0);
    assert(law.ratio({0,0})==1);
    auto flip=Bend::change({0,1},{0,-1});
    assert(flip.north==-1 && flip.east==0);
    auto crossing=Bend::change({-.1f,.99f},{.1f,.99f});
    assert(crossing.east>0 && crossing.north>0);
    static CardPassage empty;
    Pairs pairs;
    pairs.observe(empty,5000,0,1,18,Bends);
    pairs.observe(empty,5000,1,0,18,Bends);
    pairs.observe(empty,6000,1,0,0,Bends);
    assert(pairs.previous.weight && !pairs.unavailable);
    pairs.observe(empty,6500,1,0,18,Bends);
    pairs.observe(empty,6500,1,0,18,Bends);
    pairs.observe(empty,5700,0,1,18,Bends);
    assert(!pairs.previous.weight && pairs.unavailable==1);
    pairs.observe(empty,8000,1,0,18,Bends);
    assert(pairs.previous.weight && pairs.unavailable==1);
    pairs.reset();
    assert(!pairs.previous.weight && pairs.unavailable==1);
}
}
