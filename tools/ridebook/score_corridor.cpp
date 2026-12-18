// SPDX-License-Identifier: GPL-3.0-only
// Replay a masked receiver gap through the actual card reader. Keep the
// reference position outside this process until the forecasts are frozen.
#include "../../firmware/atlas_pro/src/card_network.h"
#include "../../firmware/atlas_pro/src/flight_forecast.h"
#include <cstdio>

namespace {
using namespace badge;
struct File {
    FILE* f;
    mutable unsigned reads=0;
    static bool get(const void* ptr,size_t at,void* out,size_t n){
        auto& self=*static_cast<const File*>(ptr);++self.reads;
        return !std::fseek(self.f,long(at),SEEK_SET) && std::fread(out,1,n,self.f)==n;
    }
};
// Same measured hypotheses, single-path cursor, original 70 s motion window.
struct Cursor {
    const card::Network& net;
    bool component(float t,int i,field::Component& c,field::TravelLimit limit)const{return net.component(t,i,c,limit);}
    bool relative(field::Axis a,field::Axis b,float& zero,int& sign)const{return net.relative(a,b,zero,sign);}
    field::Pose trace(field::Axis a,float s,float* reached)const{return net.trace(a,s,reached);}
};
void emit(const MapEstimate& e,unsigned reads){
    if(!e.visible()){std::printf("missing %u\n",reads);return;}
    auto& d=*e.density();
    std::printf("%s %u %.9g %.9g %.9g",d.partial?"partial":"complete",reads,d.omittedMass,e.pose.p.x,e.pose.p.y);
    bool ok=ridebook::energyPoints(d,[&](unsigned j,float s){return e.axes.at(j,s).p;},
        [&](unsigned j,float s){return forecastTracks(e,j,s);},
        [&](unsigned,float x,float y,float p){std::printf(" %.9g %.9g %.9g",x,y,p);return true;});
    if(!ok)std::abort();
    std::puts("");
}
}
int main(int argc,char** argv){
    if(argc!=2)return 1;
    File file{std::fopen(argv[1],"rb")};
    if(!file.f || std::fseek(file.f,0,SEEK_END))return 1;
    MapBytes tracks{&file,size_t(std::ftell(file.f)),File::get};
    static card::Network net;
    static ridebook::PositionDensity law;
    float x,y,accuracy,speed,bearing,age;
    while(std::scanf("%f%f%f%f%f%f",&x,&y,&accuracy,&speed,&bearing,&age)==6){
        net.reset();file.reads=0;
        float a=bearing*.017453293f;
        net.observe({1,{x,y},{speed*sinf(a),speed*cosf(a)},accuracy,true,speed});
        if(!net.refresh(1000,tracks)){
            emit({},file.reads);emit({},file.reads);continue;
        }
        MapEstimate before;
        Cursor cursor{net};before.network(law,cursor,1+age,"control");emit(before,file.reads);
        auto now=uint32_t(1000+age*1000);
        for(;;){
            MapEstimate trial;
            trial.network(law,net,1+age,"trial");
            if(!net.due(now) || !net.refresh(now,tracks)){emit(trial,file.reads);break;}
        }
    }
    std::fclose(file.f);
    return std::feof(stdin)?0:1;
}
