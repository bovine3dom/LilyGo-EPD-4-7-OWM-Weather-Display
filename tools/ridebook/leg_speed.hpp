// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
namespace ridebook {
// Conditional running speed on ONE leg. Only a stop hypothesis can supply a stationary prior.
// A recent stretch of measured movement lasts longer than a single Doppler sample.
struct LegSpeed {
    static constexpr float Fast=30,Slow=120; // seconds to retire each residual
    float start,knot,goal;
    struct Point {float metres,mps;};
    LegSpeed(float timetable,float doppler,float pace):goal(timetable){
        if(!std::isfinite(pace))pace=goal;
        start=std::isfinite(doppler)?doppler:pace;
        knot=goal+(pace-goal)*(1-Fast/Slow);
    }
    static Point ramp(float v,float end,float duration,float t){
        float m=v+(end-v)*(t/duration);return {.5f*(v+m)*t,m};
    }
    Point at(float t)const{
        if(t<=Fast)return ramp(start,knot,Fast,t);
        float s=.5f*(start+knot)*Fast;
        if(t<Slow){auto p=ramp(knot,goal,Slow-Fast,t-Fast);p.metres+=s;return p;}
        return {s+.5f*(knot+goal)*(Slow-Fast)+goal*(t-Slow),goal};
    }
    // Invert the same integral for the arrival. This form also works when starting from rest.
    float timeTo(float metres)const{
        if(metres<=0)return 0;
        auto crossing=[](float v,float end,float time,float d){
            float final=sqrtf(std::max(0.f,v*v+2*(end-v)*d/time));return 2*d/(v+final);};
        float first=.5f*(start+knot)*Fast;if(metres<=first)return crossing(start,knot,Fast,metres);
        metres-=first;float second=.5f*(knot+goal)*(Slow-Fast);
        if(metres<=second)return Fast+crossing(knot,goal,Slow-Fast,metres);
        return Slow+(metres-second)/goal;
    }
};
// A complete scheduled leg includes acceleration and braking in its published running time.
inline LegSpeed::Point fullLeg(float span,float duration,float t,bool launch,bool brake){
    float ramp=std::min(16.f,.2f*duration),a=launch?ramp:0,b=brake?ramp:0;
    float cruise=span/(duration-.5f*(a+b));
    if(t<a)return LegSpeed::ramp(0,cruise,a,t);
    if(t>duration-b){auto left=LegSpeed::ramp(0,cruise,b,duration-t);return {span-left.metres,left.mps};}
    return {cruise*(t-.5f*a),cruise};
}
}
