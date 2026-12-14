// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book.h"
#include "touch_ui.h"
namespace badge {
inline field::V worldAt(const Page& p,float x,float y){
    float a=(x-270)*p.scale,b=(MapRows*.5f-y)*p.scale;
    return {p.x+a*p.uy+b*p.ux,p.y-a*p.ux+b*p.uy};
}
inline Page rivieraPage(){return {-42400,-268000,365,.60f,.80f,0,0,0,0};}
inline Page countryPage(){return {-58600,-33200,515,0,1,0,0,0,0};}
inline Page followPage(field::Pose p,field::V ahead,bool terrain,const Page* prior){
    auto d=p.d;auto delta=ahead-p.p;float len=field::norm(delta);
    if(p.v>2 && len>100 && field::dot(delta,d)>0)d=delta*(1/len);
    else if(p.v<1 && prior)d={prior->ux,prior->uy};
    len=field::norm(d);d=len>.1f?d*(1/len):field::V{0,1};
    float scale=terrain?40.f:std::clamp(p.v*30/325,1.6f,6.f);
    auto centre=p.p+d*(terrain?0:160*scale);
    return {int32_t(lroundf(centre.x)),int32_t(lroundf(centre.y)),scale,d.x,d.y,0,0,0,0};
}
struct ChartBounds {
    static constexpr float ScaleLimit=16000.f;
    float west=-340000,south=-445000,east=215000,north=150000;
    bool contains(field::V p)const{return p.x>=west && p.x<=east && p.y>=south && p.y<=north;}
    // Fit the projected bounds inside the label and footer margins. Small
    // changes of track bearing can reuse the last complete overview.
    Page overview(field::Pose motion={},const Page* previous=nullptr)const{
        field::V up{0,1};
        if(motion.v>2 && motion.state!=field::Stale){
            float len=field::norm(motion.d);
            if(len>.1f && std::isfinite(len)){
                up=motion.d*(1/len);
                if(previous && field::dot(up,{previous->ux,previous->uy})>.966f)
                    up={previous->ux,previous->uy};
            }
        }
        float w=east-west,h=north-south,x=fabsf(up.x),y=fabsf(up.y);
        float scale=std::max((w*y+h*x)/512,(w*x+h*y)/840);
        return {int32_t(lroundf((west+east)*.5f)),int32_t(lroundf((south+north)*.5f)),
            scale,up.x,up.y,0,0,0,0};
    }
    float maxScale()const{return std::clamp(hypotf(east-west,north-south)/512,850.f,ScaleLimit);}
};
class MapGesture {
    Contacts start{};Page initial{};bool moved=false;
    static field::V mid(const Contacts& c){return c.n==1?field::V{float(c.p[0].x),float(c.p[0].y)}:
        field::V{.5f*(c.p[0].x+c.p[1].x),.5f*(c.p[0].y+c.p[1].y)};}
public:
    bool moving()const{return moved;}
    void end(){start={};moved=false;}
    bool update(Contacts c,Page current,Page& out,ChartBounds bounds={}){
        if(!c.n || c.n>2)return false;
        if(c.n==2 && c.id[0]>c.id[1]){std::swap(c.id[0],c.id[1]);std::swap(c.p[0],c.p[1]);}
        if(c.n!=start.n || c.id[0]!=start.id[0] || (c.n==2 && c.id[1]!=start.id[1])){
            start=c;initial=current;return false;
        }
        auto before=mid(start),after=mid(c);float scale=initial.scale,ux=initial.ux,uy=initial.uy;
        bool changed=field::norm(after-before)>=7;
        if(c.n==2){
            float dx0=start.p[1].x-start.p[0].x,dy0=start.p[1].y-start.p[0].y;
            float dx=c.p[1].x-c.p[0].x,dy=c.p[1].y-c.p[0].y;
            float old=hypotf(dx0,dy0),now=hypotf(dx,dy);
            if(old>=14 && now>=14){
                float co=(dx0*dx+dy0*dy)/(old*now),si=(dx0*dy-dy0*dx)/(old*now);
                ux=initial.ux*co-initial.uy*si;uy=initial.uy*co+initial.ux*si;
                scale=std::clamp(initial.scale*old/now,.85f,bounds.maxScale());
                changed|=fabsf(old-now)>=5 || fabsf(si)>.035f;
            }
        }
        if(!moved && !changed)return false;
        auto anchor=worldAt(initial,before.x,before.y);
        float a=(after.x-270)*scale,b=(MapRows*.5f-after.y)*scale;
        out=initial;out.x=int32_t(lroundf(std::clamp(anchor.x-a*uy-b*ux,bounds.west,bounds.east)));
        out.y=int32_t(lroundf(std::clamp(anchor.y+a*ux-b*uy,bounds.south,bounds.north)));
        out.scale=scale;out.ux=ux;out.uy=uy;moved=true;
        return out.x!=current.x || out.y!=current.y || out.scale!=current.scale || out.ux!=current.ux || out.uy!=current.uy;
    }
};
}
