// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "line_limits.hpp"

namespace ridebook {
// Seconds to retire the instantaneous speed and the longer pace residual.
struct SpeedMemory {float speed=30,pace=120;};
// A directed running leg. SI units. The same integral gives distance,
// velocity, arrival time and the inverse clock used by the train picker.
struct LegSpeed:TrainRates {
    static constexpr float Fast=SpeedMemory{}.speed,Slow=SpeedMemory{}.pace;
    struct Point {float metres,mps;};
    float start,knot,goal,first,second;
    float span=INFINITY,duration=INFINITY,brakeAt=INFINITY,finish=0,brake=Brake;
    // The unimpeded run has two linear ramps. A large discrepancy can
    // require longer than the usual 30 s to approach the measured pace.
    LegSpeed(float timetable,float doppler,float pace,SpeedMemory memory={}):goal(timetable){
        pace=std::isfinite(pace)?std::min(pace,Top):goal;
        start=std::isfinite(doppler)?std::min(doppler,Top):pace;
        knot=goal+(pace-goal)*(1-memory.speed/memory.pace);
        auto change=[](float v,float w){return v<w?(w-v)/Power:(v-w)/Brake;};
        first=std::max(memory.speed,change(start,knot));
        second=std::max(memory.pace-memory.speed,change(knot,goal));
    }
    static Point ramp(float v,float end,float seconds,float t){
        float m=v+(end-v)*(t/seconds);return {.5f*(v+m)*t,m};
    }
    static float crossing(float v,float slope,float d){
        if(d<=0)return 0;
        float finalSpeed=sqrtf(std::max(0.f,v*v+2*slope*d));
        return 2*d/(v+finalSpeed);
    }
private:
    // Retain the unrestricted ramps for a fresh anchor or a change of pace.
    const SpeedStrip* track=nullptr;
    float origin=0,freeDuration=0,freeBrakeAt=0,fastLimit=0,usage2=1;
    bool measured=false;
    Point freeAt(float t)const{
        if(t>=duration)return {span,finish};
        if(t>=brakeAt){
            float left=duration-t;
            return {span-left*(finish+.5f*brake*left),finish+brake*left};
        }
        if(t<first)return ramp(start,knot,first,t);
        float s=.5f*(start+knot)*first;
        if(t<first+second){auto p=ramp(knot,goal,second,t-first);p.metres+=s;return p;}
        return {s+.5f*(knot+goal)*second+goal*(t-first-second),goal};
    }
    float freeTime(float metres)const{
        if(metres<=0)return 0;
        if(metres>=span)return duration;
        if(std::isfinite(span)){
            float left=span-metres,t=duration-brakeAt;
            if(left<=t*(finish+.5f*brake*t))return duration-crossing(finish,brake,left);
        }
        float d=.5f*(start+knot)*first;
        if(metres<=d)return crossing(start,(knot-start)/first,metres);
        metres-=d;d=.5f*(knot+goal)*second;
        if(metres<=d)return first+crossing(knot,(goal-knot)/second,metres);
        return first+second+(metres-d)/goal;
    }
    // Fit a trapezoid under the requested running time. The two missing
    // triangles have areas (peak-u)^2/(2a) and (peak-w)^2/(2b).
    // If even brisk service cannot fit, use the fastest feasible triangle.
    static LegSpeed unimpeded(float metres,float seconds,float u,float w){
        if(!(metres>0)){
            LegSpeed p(0,0,0);p.span=p.duration=p.brakeAt=0;return p;
        }
        float a=Power,b=Brake,peak=0;
        bool fitted=false;
        for(int pass=0;pass<2;++pass){
            float k=1/a+1/b,d=2*metres+u*u/a+w*w/b,t=seconds+u/a+w/b;
            float disc=t*t-k*d;
            if(disc>=0 && seconds>0){peak=d/(t+sqrtf(disc));fitted=peak<=Top;break;}
            if(pass){peak=sqrtf(d/k);break;}
            // Interpolate the rates by the distance shortfall. This
            // avoids a sudden drop in peak speed on slightly tighter runs.
            float fast=seconds+u/MaxPower+w/MaxBrake;
            float spare=fast*fast/(1/MaxPower+1/MaxBrake)-u*u/MaxPower-w*w/MaxBrake-2*metres;
            float f=spare>0 && disc<0?disc/(disc-k*spare):1;
            a+=(MaxPower-a)*f;b+=(MaxBrake-b)*f;
        }
        peak=std::clamp(peak,std::max(u,w),Top);
        LegSpeed p(peak,u,peak);
        p.span=metres;p.brake=b;p.finish=w;
        p.first=(peak-u)/a;p.second=0;
        float stop=(peak-w)/b;
        p.duration=fitted?seconds:(metres+.5f*((peak-u)*p.first+(peak-w)*stop))/peak;
        p.brakeAt=p.duration-stop;
        return p;
    }
    // Join the measured forward run to the reverse service-braking
    // curve at x + (v^2 - finish^2)/(2b) = span. This expression is
    // linear in x on each ramp, so at most two corners need a check.
    LegSpeed resume(float distance,float speed,float pace,SpeedMemory memory)const{
        if(distance<=0){auto p=*this;p.span=p.duration=p.brakeAt=0;return p;}
        // A position without a speed observation picks a phase on the
        // existing leg. Preserve the part of its ramp still to run.
        if(!std::isfinite(speed) && !std::isfinite(pace)){
            auto p=*this;float t=freeTime(span-distance);
            p.start=freeAt(t).mps;p.span=distance;p.duration-=t;
            p.first=std::max(0.f,p.first-t);p.brakeAt=std::max(0.f,p.brakeAt-t);return p;
        }
        if(!std::isfinite(speed))speed=pace;
        float b=brake;
        if(speed*speed>finish*finish+2*b*distance){
            // A noisy position next to the station can give less than
            // the stopping distance. Bound the forecast, keep the raw fix.
            b=std::min(MaxBrake,(speed*speed-finish*finish)/(2*distance));
            speed=std::min(speed,sqrtf(finish*finish+2*b*distance));
        }
        LegSpeed p(goal,speed,pace,memory);
        // Host trial: keep the current departure ramp if the speed agrees
        // with it. An off-profile speed still relaxes over the usual time.
        float done=span-distance;
        if(!std::isfinite(pace) && done>=0 && first>0 && knot>start &&
           speed<goal && done<.5f*first*(start+knot)){
            float launch=std::min(MaxPower,(knot-start)/first);
            float expected=sqrtf(start*start+2*launch*done);
            if(track)expected=std::min(expected,track->speed(origin+done));
            float z=(speed-expected)/2.f;
            p.first+=((goal-speed)/launch-p.first)/(1+z*z);
            p.first=std::max(.001f,p.first);
        }
        p.span=distance;p.brake=b;p.finish=finish;
        float t=0,x=0,v=p.start;
        auto join=[&](float slope){
            float d=std::max(0.f,2*b*(distance-x)+finish*finish-v*v);
            float run=d>0?d/(2*std::max(.000001f,b+slope)):0;
            if(run>=distance-x){
                p.brakeAt=p.duration=t+crossing(v,slope,distance-x);
                p.finish=std::max(0.f,v+slope*(p.duration-t));
            }else{
                float dt=crossing(v,slope,run);
                p.brakeAt=t+dt;
                p.duration=p.brakeAt+std::max(0.f,v+slope*dt-finish)/b;
            }
        };
        auto corner=[&](float w,float seconds){
            float end=x+.5f*(v+w)*seconds;
            if(end>=distance || 2*b*(distance-end)<=w*w-finish*finish){
                join((w-v)/seconds);return true;
            }
            t+=seconds;x=end;v=w;return false;
        };
        if(!corner(p.knot,p.first) && !corner(p.goal,p.second))join(0);
        return p;
    }

    struct Sample {Point point{};float seconds=0,braking=0;};
    // Merge the train's ramps with the precomputed track envelope. On
    // each overlap the two lines in v² cross at most once. Integrate the
    // lower line exactly with dt = 2 dx / (v0 + v1). The inverse visits
    // the same pieces, so a position and its timetable clock agree.
    Sample walk(float target,bool byDistance)const{
        unsigned j=track->interval(origin);
        float entry=std::min(start*start,(measured?1:usage2)*track->squared(j,origin));
        float x=0,v=sqrtf(entry);
        // An observed speed can exceed the typical utilisation. Join the
        // new profile under service braking, within the actual envelope.
        float slope=2*Brake;
        Sample result;
        auto piece=[&](float end,float squared){
            if(end<=x)return false;
            float w=sqrtf(std::max(0.f,squared)),dx=end-x,dt=2*dx/(v+w);
            if(byDistance?target<=end:target<=result.seconds+dt){
                if(byDistance){
                    float f=std::clamp((target-x)/dx,0.f,1.f);
                    float u=sqrtf(std::max(0.f,(1-f)*v*v+f*w*w));
                    result.point={target,u};if(f>0)result.seconds+=2*f*dx/(v+u);
                }else{
                    float t=target-result.seconds;
                    result.point=ramp(v,w,dt,t);result.point.metres+=x;result.seconds=target;
                }
                return true;
            }
            result.seconds+=dt;x=end;v=w;return false;
        };
        float motor=start*start;
        auto rampTo=[&](float end,float speed){
            float wanted=speed*speed;
            while(end>x){
                float next=track->points[j+1].x-origin;
                if(next<=x && j+2<track->count){++j;continue;}
                float z=j+2<track->count?std::min(next,end):end;
                float u=usage2*track->squared(j,origin+x),w=usage2*track->squared(j,origin+z);
                if(measured && usage2<1 && entry>slope*x+u){
                    float a=entry-slope*x-u,b=entry-slope*z-w;
                    if(b<0){
                        float mid=x+(z-x)*a/(a-b);
                        if(mid>x && mid<z){z=mid;w=entry-slope*z;}
                    }else w=entry-slope*z;
                    u=entry-slope*x;
                }
                float y=z==end?wanted:motor+(wanted-motor)*((z-x)/(end-x));
                float a=motor-u,b=y-w;
                if((a<0 && b>0) || (a>0 && b<0)){
                    float f=a/(a-b);
                    if(piece(x+(z-x)*f,u+(w-u)*f))return true;
                }
                if(piece(z,std::min(w,y)))return true;
                motor=y;
            }
            return false;
        };
        float stop=freeDuration-freeBrakeAt,peak=finish+brake*stop;
        float corner=std::clamp(span-.5f*(peak+finish)*stop,0.f,span);
        float one=.5f*(start+knot)*first,two=one+.5f*(knot+goal)*second;
        if((one<corner && rampTo(one,knot)) || (two<corner && rampTo(two,goal)) ||
           rampTo(corner,peak))return result;
        result.braking=result.seconds;
        if(!rampTo(span,finish))result.point={span,finish};
        return result;
    }
    void restrictTo(const SpeedStrip* strip,float from){
        track=strip;origin=from;
        float usage=fastLimit>goal?goal/fastLimit:1;
        usage2=usage*usage;
        if(!track || !(span>0) || !track->binds(from,from+span,std::max({start,knot,goal,finish})/usage))return;
        freeDuration=duration;freeBrakeAt=brakeAt;
        auto run=walk(INFINITY,true);
        duration=run.seconds;brakeAt=run.braking;
    }
public:
    Point at(float t)const{
        if(!freeDuration)return freeAt(t);
        if(t>=duration)return {span,finish};
        return walk(t,false).point;
    }
    struct Passage {float seconds,mps;};
    Passage passage(float metres)const{
        if(!freeDuration){float t=freeTime(metres);return {t,freeAt(t).mps};}
        if(metres>=span)return {duration,finish};
        auto p=walk(std::max(0.f,metres),true);return {p.seconds,p.point.mps};
    }
    float timeTo(float metres)const{return passage(metres).seconds;}
    static LegSpeed scheduled(float metres,float seconds,float u=0,float w=0,
                              const SpeedStrip* strip=nullptr,float from=0){
        // A scheduled train tends to use a fraction of the available
        // line speed. Fit that fraction to the same arrival clock as the
        // ramps. Bound the reference speed by the running average so
        // a short fast section or a gap in speed data has limited leverage.
        float fast=0;
        if(strip && metres>0 && seconds>0 && u==0 && w==0){
            float cap=std::min(Top,2*metres/seconds);
            unsigned k=strip->interval(from);
            float peak=strip->squared(k,from);
            for(;k+2<strip->count && strip->points[k+1].x<from+metres;++k)
                peak=std::max(peak,strip->points[k+1].v2);
            fast=std::min(cap,sqrtf(std::max(peak,strip->squared(k,from+metres))));
        }
        auto fit=[&](float t){
            auto p=unimpeded(metres,t,u,w);p.fastLimit=fast;p.restrictTo(strip,from);return p;
        };
        auto best=fit(seconds);
        if(!best.freeDuration || best.duration<=seconds+.05f || seconds<=0)return best;
        // Spend available slack on faster track. Solve for the free
        // running time by a bounded secant search. If the published time
        // is too short, keep the fastest physically feasible arrival.
        // The free-time parameter controls acceleration as well as cruise.
        // On long legs the top speed clips the triangle. Use the original
        // triangle time here so the solver can still reach full acceleration.
        float minimum=sqrtf((1/MaxPower+1/MaxBrake)*(2*metres+u*u/MaxPower+w*w/MaxBrake))
                       -u/MaxPower-w/MaxBrake;
        float t=seconds,err=best.duration-seconds,slope=1,lo=minimum,hi=seconds;
        for(int i=0;i<16 && hi-lo>.001f;++i){
            float next=t-err/slope;
            if(next<=lo && lo==minimum)next=lo;
            else if(!(lo<next && next<hi) || i>=6)next=(lo+hi)*.5f;
            if(next==t)break;
            auto p=fit(next);float delta=p.duration-seconds;
            if(fabsf(delta)<fabsf(best.duration-seconds))best=p;
            if(fabsf(delta)<.05f || (next==minimum && delta>0))break;
            if(delta>0)hi=next;else lo=next;
            slope=std::max(.01f,(delta-err)/(next-t));
            t=next;err=delta;
        }
        return best;
    }
    // With only a known line and a last speed, keep that speed as
    // the target. A higher posted limit supplies no motive to speed up.
    static Point coast(float v,float seconds,const SpeedStrip& strip,float from){
        v=std::min(v,Top);
        if(v<=0 || seconds<=0)return {0,std::min(v,strip.speed(from))};
        LegSpeed p(v,v,v);p.span=v*seconds;p.finish=v;
        p.duration=p.brakeAt=seconds;
        p.restrictTo(&strip,from);
        return p.at(seconds);
    }
    LegSpeed remaining(float distance,float speed,float pace,SpeedMemory memory={})const{
        auto base=*this;
        if(freeDuration){base.duration=freeDuration;base.brakeAt=freeBrakeAt;base.freeDuration=0;}
        auto p=base.resume(distance,speed,pace,memory);p.fastLimit=fastLimit;
        p.measured=std::isfinite(speed) || std::isfinite(pace);
        p.restrictTo(track,origin+span-distance);
        return p;
    }
};
}
