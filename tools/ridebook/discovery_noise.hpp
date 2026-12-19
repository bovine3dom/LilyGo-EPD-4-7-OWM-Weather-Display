// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "leg_speed.hpp"

namespace ridebook {
// Extra evidence for the service proposal, before the two route windows load.
// A motion index interval can also end at a passing time. Mix the stopping
// profile with a broad channel for through workings, holds and map errors.
struct DiscoveryNoise {
    float running=0,boardingOdds=0;
    float paceFraction=.25f,slowerFraction=.5f,paceFloor=2.5f;
    float platformMetres=85,clockSeconds=30,positionMetres=150;
    float stillMps=1.5f,recencySeconds=1200,waitSeconds=600,changeSeconds=90;
    static float square(float x){return x*x;}
    float speed(float metres,float span,float fraction,float elapsed,float mps,float sigma)const{
        if(!(running>0))return 1;
        auto p=LegSpeed::scheduled(metres,span).passage(metres*fraction);
        // Propagate location error through the local acceleration/braking
        // curve. A late train can also be held below its scheduled pace.
        float a=fraction<.5f?TrainRates::Power:TrainRates::Brake;
        float dx=hypotf(sigma,platformMetres);
        float dv=sqrtf(square(p.mps)+2*a*dx)-p.mps;
        float scale=mps>p.mps?paceFraction:slowerFraction;
        float z2=square(mps-p.mps)/(square(paceFloor)+square(dv)+square(scale*p.mps));
        float pace=1/square(1+z2/3);
        // A departure still in the future is weak support for a moving
        // train. A timing point can have a different departure rule.
        float start=1/(1+square(std::min(0.f,elapsed)/clockSeconds));
        float weight=running/(1+square(sigma/positionMetres));
        return (1-weight)+weight*pace*start;
    }
    float platform(float age,float mps,float sigma)const{
        if(!(boardingOdds>0 && age>0 && mps>=0 && sigma>=0))return 0;
        return boardingOdds*expf(-age/recencySeconds)/((1+square(mps/stillMps))*(1+square(sigma/positionMetres)));
    }
    // Seconds between the old observation and the candidate's departure,
    // allowing for the uncertain delay inferred at the moving fix.
    float presence(float wait,float radius)const{
        float scale=wait>0?waitSeconds:changeSeconds;
        return 1/(1+square(wait)/(square(scale)+square(radius)/3));
    }
};
}
