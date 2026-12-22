// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include "rail_density.hpp"
#include "../field_atlas/motion_quality.hpp"

namespace ridebook {
// Direction conditional on the measured speed. A wrapped Cauchy mixed
// with uniform noise, expressed relative to an unknown track bearing.
// The speed magnitude already has its own likelihood in PositionFactor.
struct CourseNoise {
    float weight=0,concentration=.8f,scaleMps=4;
    struct Law {
        float east=0,north=0,weight=0,rho=0;
        float ratio(float x,float y,float length)const{
            if(!weight || !(length>0))return 1;
            float cosine=std::clamp((x*east+y*north)/length,-1.f,1.f);
            return 1+weight*((1-rho*rho)/(1+rho*rho-2*rho*cosine)-1);
        }
    };
    Law observe(float east,float north,float mps)const{
        if(!(weight>0 && mps>0 && scaleMps>0 && fabsf(concentration)<1) || !std::isfinite(mps))return {};
        float norm=hypotf(east,north);
        if(!(norm>0 && std::isfinite(norm)))return {};
        return {east/norm,north/norm,std::min(1.f,weight),concentration*mps/hypotf(mps,scaleMps)};
    }
};

// Distances in local metres. Keep the receiver model separate from the
// timetable, the process noise and any station-event decision.
struct PositionNoise {
    float mapM=12;            // centre-line, parallel tracks and timestamp error
    float tail=4;             // squared residual at half the small-error slope
    float memoryS=6;          // correlated samples from one receiver
    float lostPrior=.01f;     // prior odds of a missing motion hypothesis
    float recoveryM=1500;     // length scale of that hypothesis
    float speedPower=1,speedMps=2;
    float phonePower=1,lagAcceleration=.55f;
    CourseNoise course; // Automatic boarding has its own phone course weight.
    float speedMemoryS=0; // Zero shares the horizontal correlation time.
    field::MotionCalibration motion{};
    PositionNoise forMotion(field::MotionQuality q)const{
        auto n=*this;
        if(q.speed)n.speedMps=sqrtf(motion.variance(speedMps,q));
        n.course.weight*=motion.alignment(q);
        return n;
    }
    // The outer exponent tempers the joint likelihood. Adjust the inner
    // Doppler exponent so the net exponent uses its own correlation time.
    PositionNoise forGap(float age)const{
        auto n=*this;
        if(speedMemoryS>0 && age>0 && speedMemoryS!=memoryS)
            n.speedPower*=-expm1f(-age/speedMemoryS)/power(age);
        return n;
    }
    // The badge reports a series of correlated fixes. Include unresolved
    // receiver-to-track error here, separately from the reported fix radius.
    // See docs/gps-confidence.md for paired ride replays.
    static PositionNoise onboard(){
        PositionNoise n;n.mapM=20;n.memoryS=15;return n;
    }
    // The Doppler error includes prediction uncertainty perpendicular
    // to the position coordinate. A broad cell has a lower peak.
    float speedLikelihood(float v,CellSpeeds::Moment cell)const{
        float v0=speedMps*speedMps,s2=v0+cell.variance,delta=v-cell.mean;
        float z=1+delta*delta/(tail*s2);
        float p=sqrtf(v0/s2)/(z*z);
        return speedPower==1?p:powf(p,speedPower);
    }

    // Can this speed resolve motion away from rest? This compares
    // resolutions for choosing a grid. Always apply the likelihood.
    bool resolvesMotion(float v,float power)const{
        return v>0 && std::isfinite(v) && power*speedPower*v*v>speedMps*speedMps;
    }

    static float android(float r68){
        // Isotropic normal: 68% circle = sqrt(-2 log(.32)) per-axis sigmas.
        // At planetary scale the observation is effectively uniform on a run.
        return hypotf(5.f,std::min(r68,4.e7f)/1.5095922f);
    }
    float power(float age)const{
        return age>0 && memoryS>0?-expm1f(-age/memoryS):1.f;
    }
};

// Automatic matching has an open set. A measured position can come
// from a train or from a rider who has yet to board. The latter can
// stand on a platform too. Compare the same lateral residual under two
// normalised heavy-tailed kernels. A coarse report has a Bayes factor
// close to one. This gate partitions the mass; within the rail branch
// the existing conditional alignment and train laws divide that mass.
struct MobilityNoise {
    float railPrior=.8f,switchS=300,sharedS=6;
    // Probability of covering the distance to a boarding point from
    // the previous area hypothesis. Heavy tails allow faster transfers.
    float accessMps=.85f,platformM=45,motionS=40,reachPower=1;
    float reachable(float dt,float metres,float sigma,float speed)const{
        if(!(metres>0 && sigma>=0 && reachPower>0))return 1;
        float drift=accessMps*dt;
        float travel=speed>0 && motionS>0?speed*motionS*-expm1f(-dt/motionS):0;
        float scale=platformM*platformM+sigma*sigma+drift*drift+travel*travel;
        return expf(-reachPower*log1pf(metres*metres/std::max(1.f,scale)));
    }
    float railM=12,areaM=120,tail=4,positionPower=1;
    float walkMps=1.4f,walkSigma=.55f,walkOdds=16;
    float slowMps=2,fastMps=18,speedPower=1;
    field::MotionCalibration motion{};
    float evidence(float distance,float sigma,float speed,field::MotionQuality quality={})const{
        float gain=0;
        if(std::isfinite(distance) && distance>=0 && sigma>=0 && std::isfinite(sigma)){
            float a=sigma*sigma+railM*railM,b=sigma*sigma+areaM*areaM;
            float square=distance*distance/tail;
            gain=positionPower*(.5f*log1pf((b-a)/a)-1.5f*(log1pf(square/a)-log1pf(square/b)));
        }
        // Both states can be stationary. A walking pace favours the
        // area law. Fast motion increasingly favours the railway.
        if(speed>=0 && std::isfinite(speed)){
            float z=(speed-walkMps)/walkSigma;
            gain+=speedPower*motion.confidence(speed,slowMps,quality)*(log1pf(speed*speed/(slowMps*slowMps))-log1pf(speed*speed/(fastMps*fastMps))
                              -log1pf(walkOdds*expf(-.5f*z*z)));
        }
        return gain;
    }
};
struct MobilityOdds {
    float at=NAN,logRail=0;
    float previousM=NAN,previousSigma=0,previousSpeed=-1;
    float probability(bool rail=true)const{
        float u=expf(-fabsf(logRail));
        return ((logRail>=0)==rail?1:u)/(1+u);
    }
    void observe(float t,float distance,float sigma,float speed,const MobilityNoise& m,field::MotionQuality quality={}){
        float dt=t-at;
        bool first=!std::isfinite(at);
        float change=first || !(m.switchS>0)?1:-expm1f(-std::max(0.f,dt)/m.switchS);
        float power=first || !(m.sharedS>0)?1:-expm1f(-fabsf(dt)/m.sharedS);
        if(dt<0 && m.switchS>0)power*=expf(dt/m.switchS);
        // Only area -> rail requires reaching a track. A train which
        // was already on the railway retains its own survival probability.
        float access=first || dt<=0 || !(m.positionPower>0)?1:
            m.reachable(dt,previousM,previousSigma,previousSpeed);
        float board=change*m.railPrior*access,leave=change*(1-m.railPrior);
        float a=(1-leave)*probability()+board*probability(false);
        float b=(1-board)*probability(false)+leave*probability();
        logRail=logf(a)-logf(b)+power*m.evidence(distance,sigma,speed,quality);
        if(first || dt>0){
            at=t;previousM=distance;previousSigma=sigma;previousSpeed=speed;
        }
    }
};

// A train identity need not determine its physical route. Compare the
// union of supplied alignments with a local railway outside that set.
// These are conditional alternatives for ONE measurement, not another
// independent fix. Store log odds so later observations can undo a miss.
struct AlignmentNoise {
    float prior=.001f;         // prior probability of another alignment
    float memoryS=600;         // persistence between observed epochs
    float searchM=1500;        // spatial penalty for searching the network
    float power=1;
};
struct AlignmentOdds {
    int64_t stamp=0;
    float logOdds=0;
    float probability(bool local=true)const{
        if(!stamp)return local?0.f:1.f;
        float u=expf(-fabsf(logOdds));
        return ((logOdds>=0)==local?1:u)/(1+u);
    }
    void observe(int64_t ms,float planned,float network,float sigma,float power,
                 const PositionNoise& pos,const AlignmentNoise& model){
        if(ms<=stamp || !(planned>=0 && network>=0 && sigma>=0 && power>0 && model.power>0) ||
           !std::isfinite(planned+network+sigma) || !(model.prior>0 && model.prior<1))return;
        // Marginalise the along-track coordinate of the heavy-tailed
        // spatial kernel. A broad fix makes a small lateral error weak.
        float v=sigma*sigma+pos.mapM*pos.mapM;
        auto penalty=[&](float d){return 1.5f*log1pf(d*d/(pos.tail*v));};
        float change=stamp && model.memoryS>0?-expm1f(-.001f*(ms-stamp)/model.memoryS):1.f;
        float a=(1-change)*probability()+change*model.prior;
        float b=(1-change)*probability(false)+change*(1-model.prior);
        float gain=penalty(planned)-penalty(network)-.5f*log1pf(model.searchM*model.searchM/v);
        logOdds=logf(a)-logf(b)+power*model.power*gain;
        stamp=ms;
    }
};

// A timetable can lose resolving power in a long gap. In the shared
// regime, paths retain their lateral geometry but draw progress from
// the common predictive distribution, e.g. trains following a queue.
struct SharedPace {
    float fraction=0,seconds=600,lateS=0,minimum=.1f;
    float reliance(float lag)const{
        if(!lateS)return 1;
        float d=std::max(0.f,lag);
        return minimum+(1-minimum)*d*d/(lateS*lateS+d*d);
    }
    float probability(float gap)const{
        return gap>0 && seconds>0?fraction*-expm1f(-gap/seconds):0;
    }
    static float mix(float p,float own,float shared){
        if(!p || !std::isfinite(own) || !std::isfinite(shared))return own;
        float peak=std::max(own,shared);
        return peak+logf((1-p)*expf(own-peak)+p*expf(shared-peak));
    }
};

// At a platform the rider can still board another train.
// Between measurements allow a fresh choice, conditional on
// the PREVIOUS location and speed. A new fix supplies its likelihood once.
struct BoardingNoise {
    float memoryS=600,radiusM=150,speedMps=2;
    bool refresh=true,wide=true;
    float courseWeight=.8f;
    // The measured course is a unit vector, or zero when absent.
    // Average cos²(half angle) over bearing uncertainty. This controls
    // resolution along the new track, never a second likelihood.
    static float forward(float dot,float length,float alignment){
        if(!(length>0) || !std::isfinite(dot))return .5f;
        return .5f+.5f*std::clamp(dot/length,-1.f,1.f)*alignment;
    }
    float exposure(float distance2,float sigma,float speed,field::MotionQuality quality={})const{
        if(!(radiusM>0 && speedMps>0 && distance2>=0 && sigma>=0 && speed>=0))return 0;
        // Mean of Gaussian platform and slow-motion kernels under the
        // receiver errors. A broad fix has less authority at the centre.
        float r2=radiusM*radiusM,v=r2+sigma*sigma;
        float s2=field::MotionCalibration{}.variance(speedMps,quality);
        return (r2/v)*(speedMps/sqrtf(s2))*expf(-.5f*(distance2/v+speed*speed/s2));
    }
    // Mix once across all resident services. The same transition on
    // individual pairs would depend on the choice of reference service.
    template<size_t N> bool predict(std::array<float,N>& mass,unsigned n,float previous,float elapsed)const{
        if(n<2 || n>N || !(memoryS>0 && elapsed>0 && previous>0))return false;
        float k=previous*-expm1f(-elapsed/memoryS);
        float share=k/n;
        if(!(share>0))return false; // Preserve even log odds beyond the float probability range.
        for(unsigned i=0;i<n;++i)mass[i]=(1-k)*mass[i]+share;
        return true;
    }
};

// One horizontal observation on a dated run. Integrate the likelihood on
// the actual position cells, including loops, zero-width platform atoms,
// both departure phases and the open/tunnel history already in their CDFs.
struct PositionFactor {
    PositionNoise noise;
    float variance,weight;
    PhaseLikelihood score;
    float evidence=0,marginal=0,gridVariance=0,other=0,disrupted=0;
    explicit PositionFactor(float sigma,float power=1,PositionNoise model={}):
        noise(model),variance(sigma*sigma+model.mapM*model.mapM),weight(power){}

    // Approximate the path back from a measured anchor to an earlier
    // observation. Condition displacement and speed jointly: Doppler
    // narrows the possible travel, with increasing acceleration variance.
    struct Travel {float mean,variance,weight,speedVariance;};
    Travel previous(CellSpeeds::Moment cell,float seconds,float speed)const{
        float dt=seconds,dv=noise.lagAcceleration*dt,q=dv*dv;
        float xx=dt*dt*(cell.variance+q/3),xv=dt*(cell.variance+q/2);
        float distance=dt*cell.mean,vv=cell.variance+q;
        if(!(speed>=0 && std::isfinite(speed)) || noise.speedPower<=0)return {distance,xx,1,vv};
        float gain=xv/(vv+noise.speedMps*noise.speedMps/noise.speedPower);
        return {std::max(0.f,distance+gain*(speed-cell.mean)),std::max(0.f,xx-gain*xv),
                noise.speedLikelihood(speed,{cell.mean,vv}),vv};
    }

    // A Gaussian core and polynomial tails. A discrepancy on the scale
    // of the uncertainty is common. Very distant reflections have finite cost.
    float likelihood(float squared)const{
        float v=1+squared/(noise.tail*variance);
        return std::max(1e-15f,1/(v*v));
    }
    // Mean likelihood on a straight rail. Along-track distances are
    // signed, relative to the foot of the perpendicular from the fix.
    // After scaling, integrate 1/(1+x²)² exactly. Its primitive is
    // (atan(x) + x/(1+x²))/2. A narrow peak can lie between samples.
    float chord(float from,float to,float across)const{
        if(from==to)return likelihood(from*from+across*across);
        float core=noise.tail*variance,scale=core+across*across;
        float unit=1/sqrtf(scale),peak=core/scale;
        float a=from*unit,b=to*unit,width=fabsf(to-from)*unit;
        float product=a*b,denom=(1+a*a)*(1+b*b);
        float theta=atan2f(width,1+product);
        float mean;
        if(product>1){
            // In the far tail the two terms nearly cancel. Use
            // theta - sin(theta) and a positive remainder instead.
            float root=sqrtf(denom),z=theta*theta;
            float diff=theta<.25f?theta*z*(1.f/6-z*(1.f/120-z/5040)):theta-width/root;
            float sum=a+b;
            mean=diff/width+sum*sum/(denom*(root+product-1));
        }else mean=theta/width+(1-product)/denom;
        return std::max(1e-15f,.5f*peak*peak*mean);
    }
    template<class Residual>
    bool evaluate(const PositionDensity& d,RunKey key,Residual squared,const CellSpeeds* speeds=nullptr,float v=NAN){
        return integrate(d,key,[&](float chain,unsigned,int){return likelihood(squared(chain));},speeds,v);
    }
    template<class Sample>
    bool integrate(const PositionDensity& d,RunKey key,Sample sample,const CellSpeeds* speeds=nullptr,float v=NAN){
        // Three-point Gauss-Legendre for signals with no chord integral.
        return cells(d,key,[&](float a,float b,unsigned phase,int cell){
            float middle=a+.5f*(b-a);
            auto at=[&](float s){return sample(s,phase,cell);};
            float l=at(middle);
            if(b<=a)return l;
            float offset=.387298335f*(b-a);
            return (8*l+5*(at(middle-offset)+at(middle+offset)))/18;
        },speeds,v);
    }
    template<class Average>
    bool cells(const PositionDensity& d,RunKey key,Average average,const CellSpeeds* speeds=nullptr,float v=NAN,
               float* spatial=nullptr){
        if(spatial)*spatial=0;
        if(!d.n || d.partial || !(d.total>0))return false;
        evidence=marginal=gridVariance=other=disrupted=0;
        bool doppler=speeds && v>=0 && std::isfinite(v);
        float regime=doppler?speeds->disruption:0;
        float stop=regime?noise.speedLikelihood(v,{}):0;
        bool seen[2]={};
        for(unsigned j=0;j<d.n;++j){
            const auto& p=d.paths[j];
            if(!sameRun(key,p.key) || seen[p.alternate])return false;
            seen[p.alternate]=true;
            float fraction=p.mass/d.total;
            if(p.alternate)other=fraction;
            for(int i=0;i<MotionLaw::Cells;++i){
                float a=p.x[i],width=p.x[i+1]-a;
                int cell=p.reverse?MotionLaw::Cells-1-i:i;
                float l=average(a,p.x[i+1],p.alternate,cell);
                float mass=fraction*p.law.mass(i);
                if(spatial)*spatial+=mass*(weight==1?l:powf(l,weight));
                float joint=doppler?l*noise.speedLikelihood(v,speeds->cells[p.alternate][cell]):l;
                float tempered=weight==1?joint:powf(joint,weight);
                if(regime && speeds->slowTail>0){
                    disrupted+=mass*tempered*speeds->disruptedGiven(cell);
                }else if(regime){
                    // Two operating states share the same position cells.
                    // Mix their powered *joint* likelihoods once. The second
                    // marginal is the numerator for the regime posterior.
                    float held=(1-speeds->interruption)*joint+speeds->interruption*l*stop;
                    float h=regime*(weight==1?held:powf(held,weight));
                    disrupted+=mass*h;
                    tempered=(1-regime)*tempered+h;
                    joint=(1-regime)*joint+regime*held;
                }
                evidence+=mass*joint;
                gridVariance+=mass*width*width/12;
                score.phase[p.alternate][cell]=tempered;
                marginal+=mass*tempered;
            }
        }
        // An alternative can have negligible mass, or be the only phase.
        for(int i=0;i<2;++i)if(!seen[i])std::fill_n(score.phase[i],MotionLaw::Cells,1.f);
        return std::isfinite(evidence) && evidence>0;
    }
    // Moment approximation for a delayed report. Mix the measured
    // trajectory law with the current one. This keeps the integrated
    // likelihood for route choice while allowing later motion to vary.
    void retain(float correlation){
        for(auto& row:score.phase)for(auto& x:row)
            x=correlation*x+(1-correlation)*marginal;
    }
    float apply(RideSession& trip,uint32_t fix,uint32_t at)const{
        auto& joint=trip.joint;
        if(joint.fix!=fix)joint.n=0;
        joint.fix=fix;
        auto state=joint.get(trip.selected,other);
        if(!state)return 1;
        float gain=state->conditionAt(score,at);
        if(!joint.at || int32_t(at-joint.at)>0)joint.at=at;
        ++trip.revision;
        return gain;
    }
    // Approximate marginal likelihood of reacquiring this track outside
    // the current cells. A large along-track error can mean our forecast
    // was wrong. A large *cross-track* error also penalises that explanation.
    float recovery(float lateral)const{
        float scale=sqrtf(variance);
        return noise.lostPrior*(scale/(noise.recoveryM+scale))*likelihood(lateral*lateral);
    }
};
}
