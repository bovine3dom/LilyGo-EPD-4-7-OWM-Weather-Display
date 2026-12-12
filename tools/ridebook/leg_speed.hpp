// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>

namespace ridebook {
// A directed running leg. SI units. The same integral gives distance,
// velocity, arrival time and the inverse clock used by the train picker.
struct LegSpeed {
    static constexpr float Power=.55f,Brake=.70f,MaxPower=1.f,MaxBrake=1.1f,Top=100.f;
    static constexpr float Fast=30,Slow=120; // seconds to retire each measured residual
    struct Point {float metres,mps;};
    float start,knot,goal,first,second;
    float span=INFINITY,duration=INFINITY,brakeAt=INFINITY,finish=0,brake=Brake;
    // The unimpeded run has two linear ramps. A large discrepancy can
    // require longer than the usual 30 s to approach the measured pace.
    LegSpeed(float timetable,float doppler,float pace):goal(timetable){
        pace=std::isfinite(pace)?std::min(pace,Top):goal;
        start=std::isfinite(doppler)?std::min(doppler,Top):pace;
        knot=goal+(pace-goal)*(1-Fast/Slow);
        auto change=[](float v,float w){return v<w?(w-v)/Power:(v-w)/Brake;};
        first=std::max(Fast,change(start,knot));
        second=std::max(Slow-Fast,change(knot,goal));
    }
    static Point ramp(float v,float end,float seconds,float t){
        float m=v+(end-v)*(t/seconds);return {.5f*(v+m)*t,m};
    }
    static float crossing(float v,float slope,float d){
        if(d<=0)return 0;
        float finalSpeed=sqrtf(std::max(0.f,v*v+2*slope*d));
        return 2*d/(v+finalSpeed);
    }
    Point at(float t)const{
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
    float timeTo(float metres)const{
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
    static LegSpeed scheduled(float metres,float seconds,float u=0,float w=0){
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
    LegSpeed remaining(float distance,float speed,float pace)const{
        if(distance<=0){auto p=*this;p.span=p.duration=p.brakeAt=0;return p;}
        // A position without a speed observation picks a phase on the
        // existing leg. Preserve the part of its ramp still to run.
        if(!std::isfinite(speed) && !std::isfinite(pace)){
            auto p=*this;float t=timeTo(span-distance);
            p.start=at(t).mps;p.span=distance;p.duration-=t;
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
        LegSpeed p(goal,speed,pace);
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
};
}
