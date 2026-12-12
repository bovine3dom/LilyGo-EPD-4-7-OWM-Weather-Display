// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/sky_survey.h"
#include <cassert>
using namespace ridebook::sky;

// IGS final orbits 2024/015, PRN 02, Engelberg. First two angles at 00:00 and 00:15 GPST.
int main(){
    Sky sky;Site place(8.4025f,46.8195f);Bearing b;
    assert(!sky.observe(2,0,place,78,82,0x40));
    assert(!sky.observe(2,1,place,78,82,0x40));
    assert(!sky.observe(2,900,place,104,77,0xd0));
    assert(!sky.observe(3,900,place,104,77,0xc0));
    assert(!sky.predict(2,900,place,b));
    assert(sky.observe(2,900,place,104,77,0xc0));
    assert(sky.predict(2,4500,place,b) && b.guard==5 && fabs(b.az-135)<3 && fabs(b.el-51)<3);
    assert(!sky.predict(2,899,place,b) && !sky.predict(2,8101,place,b));
    assert(!sky.predict(2,1000,Site(NAN,NAN),b));
    assert(!sky.observe(2,1800,place,104,77,0xc0));  // frozen bearing
    assert(sky.predict(2,8100,place,b) && b.guard==10);
    sky.clear();assert(!sky.predict(2,1800,place,b));
    uint8_t horizon[72]{};
    b={359,20,3};assert(b.exposure(horizon)==Exposure::Clear);
    horizon[0]=50;assert(b.exposure(horizon)==Exposure::Unknown);
    memset(horizon,50,72);assert(b.exposure(horizon)==Exposure::Blocked);
    horizon[71]=255;assert(b.exposure(horizon)==Exposure::Unknown);
    b={120,3,5};assert(b.exposure(horizon)==Exposure::Blocked);
    b.el=-10;assert(b.exposure(horizon)==Exposure::Unknown);

    badge::SkySurvey survey;
    auto sample=[&](uint32_t t,uint32_t rx,unsigned az,unsigned el){
        uint8_t solution[72]{},channels[20]{};
        double xyz[3]={4326085.54,639013.61,4628785.91};
        solution[4]=3;memcpy(solution,&rx,4);memcpy(solution+24,xyz,sizeof(xyz));
        survey.solution(t,solution,sizeof(solution));
        memcpy(channels,&rx,4);channels[4]=1;channels[9]=2;channels[10]=0xc0;
        channels[13]=el;channels[14]=az;channels[15]=az>>8;
        survey.channels(t+100,channels,sizeof(channels));
    };
    sample(0,2000,78,82);sample(900000,902000,104,77);
    assert(survey.updates==1 && survey.compared==0);
    float x,y;
    assert(survey.reference(900200,x,y) && fabsf(x)<100000 && fabsf(y)<100000);
    assert(survey.forecast(900200,2,place,b) && b.guard==2);
    assert(!survey.forecast(1100000,2,place,b) && !survey.reference(1100000,x,y));
    sample(1800000,1802000,117,71);
    assert(survey.bearings==3 && survey.compared==1 && survey.within5==1);
    sample(1950000,100,124,69);
    assert(survey.breaks==1 && survey.compared==1);
    assert(!survey.forecast(1950200,2,place,b));
}
