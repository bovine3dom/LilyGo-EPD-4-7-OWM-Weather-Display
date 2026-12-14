// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_schedule.h"
#include "card_chart.h"
#include "card_context.h"
#include "ride_fix.h"
#include "rail_display.h"
#include "world_zones.h"
#include "../../../tools/ridebook/route_profile.hpp"
#include "../../../tools/ridebook/position_factor.hpp"

namespace badge::card {
// Two alternative corridors for the same train, date and call. Keep the route
// posterior through a gap. A shared track or an uninformative fix leaves it intact.
class RouteOdds {
    float logOdds=0;
    int64_t last=0;
public:
    void start(float first){logOdds=std::log(first/(1-first));last=0;}
    float primary()const{return 1.f/(1.f+std::exp(-logOdds));}
    void updateLogOdds(float delta){logOdds=std::clamp(logOdds+delta,-7.f,7.f);}
    void observe(int64_t utc,float first,float other,float sigma){
        if(utc<=last || !(first>=0 && other>=0 && sigma>=0))return;
        // A 40 m strip covers adjacent tracks and map error. Beyond the strip a
        // heavy tail lets a later fix undo a wrong turn. Temper correlated epochs.
        auto loss=[&](float d){
            float e=std::max(0.f,d-40.f);
            return std::log1p(e*e/(900+sigma*sigma));
        };
        float evidence=loss(other)-loss(first);
        if(!evidence)return;
        float weight=last?std::min(.5f,float(utc-last)/12):.5f;
        updateLogOdds(weight*evidence);
        last=utc;
    }
};

// A bounded, resident view of a selected run. Each physical alignment has
// its own distance coordinate. RailFusion owns all timing and motion.
class CardPassage {
    // Retain every call that fits the service clock, including short
    // suburban legs. Keep the vertex and alternative-path budgets fixed.
    static constexpr unsigned Legs=ridebook::Timetable::MaxStations-1,Vertices=4097;
public:
    struct Branch {
        sd::RouteProfile profile;
        ContextWindow context;
        ridebook::Timetable tt;
        ridebook::RideSession trip;
        ridebook::RailFusion fusion;
        ridebook::TunnelAnchor anchor{};
        sd::CurveLeg legs[Legs];
        sd::CurveVertex points[Vertices];
        ridebook::RunPlan plan()const{return tt.plan(trip.selected);}
        ridebook::RailQuery query(uint32_t now){return fusion.query(tt,trip,anchor,now);}
        void start(ridebook::RunKey key,bool trafficTrial){
            // Reinitialise the session directly in PSRAM, off the UI task stack.
            trip.~RideSession();new(&trip) ridebook::RideSession();
            trip.pin(key);anchor={};
            auto noise=ridebook::fieldMotion();
            if(trafficTrial)noise.meets=context.traffic();
            fusion.reset(noise);
        }
    };
private:
    Branch paths[2];
    sd::RouteCard route;
    ContextCard context;
    sd::RouteProfile::Scratch scratch;
    sd::Hit call{};
    ridebook::DatedCall calls[Legs+1];
    StopName stops[Legs+1];
    char label[32]{};
    RouteOdds odds;
    unsigned count=0,n=0,source=0;
    int64_t last=0;
    int displayZone=-1;
    int64_t zoneCheck=0;
    unsigned preferred()const{
        if(count<2)return 0;
        if(bool(paths[0].anchor.fix.utc)!=bool(paths[1].anchor.fix.utc))return paths[1].anchor.fix.utc!=0;
        return odds.primary()<.5f;
    }
    bool covers(const CardTrain& t)const{
        if(!count || source!=t.source || !sd::same(call.key,t.match.at.key) || t.match.at.seq<call.seq)return false;
        unsigned i=t.match.at.seq-call.seq;
        if(i+1==n && call.seq+n==t.run.count && calls[i].arrival==t.here.utc)return true;
        // Refill near the last retained call. Keep the existing observation
        // history while the next few calls still fit in this window.
        return i+1<n && (!i || i+2<n || call.seq+n==t.run.count) && calls[i].departure==t.departure;
    }
    ridebook::PositionNoise noise{};
    struct Evidence {float nearest=NAN,logMass=NAN;};
    Evidence update(unsigned index,const sd::ReceiverEpoch& fix,float power){
        auto& b=paths[index];
        auto offline=[](uint32_t,uint8_t*){return false;};
        sd::CurvePosition xy{fix.lat*10,fix.lon*10};
        unsigned strip=unsigned(std::clamp(3*fix.sigmaM,45.f,100.f));
        struct Crossing {float chain,distance;};
        Crossing hits[Legs];unsigned nh=0;
        float nearest=INFINITY,unresolved=INFINITY;
        for(unsigned i=0;i+1<n;++i){
            auto& leg=b.legs[i];sd::LocatedFix p;
            auto status=route.locateFix(offline,leg,xy,0,leg.lengthCm(),strip,p);
            if(status==sd::FixStatus::NoMatch && p.lateralMetres<=750)
                status=route.locateFix(offline,leg,xy,0,leg.lengthCm(),750,p);
            if(status==sd::FixStatus::Invalid)return {};
            nearest=std::min(nearest,p.lateralMetres);
            if(status!=sd::FixStatus::Ok){
                if(status==sd::FixStatus::Ambiguous)unresolved=std::min(unresolved,p.lateralMetres);
                continue;
            }
            Crossing hit{b.tt.anchors[i].chain+.01f*p.progressCm,p.lateralMetres};
            // Incident legs can both project onto the same station.
            if(nh && hit.chain-hits[nh-1].chain<=std::max(150.f,3.f*strip)){
                if(hit.distance<hits[nh-1].distance)hits[nh-1]=hit;
            }else hits[nh++]=hit;
        }
        bool unique=nh && unresolved>nearest+20;
        // A loop may run over the same track twice, hours apart. Compare
        // the passage times only when geometry leaves several occurrences.
        // One spatial match is still useful during a severe disruption.
        unsigned best=0;
        if(nh>1){
            auto q=b.plan();float peak=0,total=0;
            for(unsigned k=0;k<nh;++k){
                auto h=hits[k];if(h.distance>nearest+20)continue;
                auto p=q.at({uint32_t(fix.utc),h.chain,1,0,fix.sigmaM});
                float prior=p.phase==ridebook::Phase::Unknown?0:ridebook::SchedulePrior::overlap(p.seconds,p.radius);
                float w=std::max(.0001f,prior)/(1+h.distance*h.distance/(900+fix.sigmaM*fix.sigmaM));
                if(w>peak){peak=w;best=k;}
                total+=w;
            }
            if(peak<.90f*total)unique=false;
        }
        auto raw=RailChart::point(fix.lon,fix.lat);
        Evidence result{nearest,NAN};
        const auto& a=b.anchor;
        // The observation belongs at its own tick, before any extrapolation
        // for Bluetooth latency. An epoch from a different clock starts afresh.
        bool dated=a.fix.utc?int32_t(fix.ms-a.at)>=0 &&
            std::abs(fix.utc-a.fix.utc-int64_t((fix.ms-a.at)/1000))<=3:b.trip.fromCall();
        auto prior=dated?b.query(fix.ms):ridebook::RailQuery{};
        ridebook::PositionFactor factor(fix.sigmaM,power,noise);
        float east=cosf(fix.lat*1.745329252e-7f)/.680720869f;
        auto residual=[&](float chain){
            auto delta=trace({int(index),1,0},chain).p-raw;
            delta.x*=east;return field::dot(delta,delta);
        };
        bool scored=prior.valid() && factor.evaluate(*prior.density,b.trip.selected,residual);
        float lost=scored?factor.recovery(nearest):0;
        if(scored){
            // Integrate the same tempered cell likelihoods for route odds.
            // Temper the residual, without changing the prior on reacquisition.
            float fallback=lost*powf(factor.likelihood(nearest*nearest),power-1);
            result.logMass=logf(factor.marginal+fallback);
            // Keep the distribution on its cells unless a unique measurement
            // resolves finer detail than the grid, or supports a missing path.
            // A station atom, a loop and the two departure phases survive an
            // imprecise observation. Their motion laws get the evidence once.
            float resolution=factor.gridVariance+noise.mapM*noise.mapM;
            float lateral2=nearest*nearest;
            // A station observation can lie at the platform reference rather
            // than the centre-line. Preserve measured dwell and release times.
            if(fix.kmh<=2)for(unsigned j=0;j<n;++j){
                auto& station=b.tt.anchors[j];
                float x=(raw.x-station.east)*east,y=raw.y-station.north;
                lateral2=std::min(lateral2,x*x+y*y);
            }
            float error=fix.sigmaM*fix.sigmaM+lateral2;
            if(!unique || (error>resolution && lost<=factor.evidence)){
                factor.apply(b.trip,a.fix.utc,fix.ms);
                return result;
            }
        }
        if(!unique)return result;
        auto [chain,distance]=hits[best];
        RideReading r{0,fix.ms,uint32_t(fix.utc),0,fix.kmh,fix.sigmaM,raw,{chain,1,distance*distance},distance<=strip};
        ridebook::StationPlaces places; // Use the resident stops for this run.
        auto previous=b.anchor;
        r.record(b.tt,b.trip,0,&places);
        anchorRide(b.anchor,r,b.tt,b.trip,0,&places);
        serviceAnchor(b.anchor,previous,r,b.plan(),r.loc);
        // Re-grid a resolved moving fix. Fuse along the same local track;
        // for reacquisition use the observation instead of averaging two
        // separated locations. Keep the unfiltered measurement in the journal.
        if(scored && b.anchor.at==fix.ms && !b.anchor.station && !prior.estimate.point.platform &&
           lost<=factor.evidence && prior.density->n==1 && fix.kmh>0){
            float spread=prior.estimate.positionSpread;
            float var=spread*spread+noise.mapM*noise.mapM;
            float error=fix.sigmaM*fix.sigmaM+distance*distance;
            float gain=var/(var+error);
            float delta=prior.estimate.point.chain-chain;
            b.anchor.fix.chain=chain+(1-gain)*delta;
            b.anchor.sigma=sqrtf(gain*error);
        }
        if(b.anchor.fix.utc==r.utc && r.kmh>=0 && r.kmh<3.6f)
            b.anchor.crossFix={raw.x,raw.y,chain,fix.sigmaM};
        return result;
    }
public:
    void positionNoise(ridebook::PositionNoise model){noise=model;}
    void clear(){count=n=0;last=0;route.remove();displayZone=-1;zoneCheck=0;}
    // During a receiver gap the clock can follow a dated run across a
    // border. Test the same weighted paths as the ribbon. Keep this
    // display choice separate from the GPS zone latch and the UTC clock.
    int localZone(const WorldZones& zones,int confirmed,int64_t utc,const MapEstimate& e,bool gap){
        if(!gap){displayZone=-1;zoneCheck=0;return confirmed;}
        if(!count || !e.visible() || !e.train.point.ok || e.axes.graph!=this || !e.axes.trace || e.density()->partial)
            return confirmed;
        if(!zoneCheck || utc<zoneCheck || utc-zoneCheck>=15){
            zoneCheck=utc;
            auto at=[&](field::V xy){return zones.locate(RailChart::latitude(xy),RailChart::longitude(xy));};
            int candidate=at(e.pose.p),offset=zones.offset(candidate,utc);
            if(offset!=WorldZones::Unknown){
                auto& law=*e.density();float mass=0;
                for(unsigned j=0;j<law.n;++j){
                    auto& p=law.paths[j];
                    for(int i=0;i<law.N;++i){
                        float w=p.mass*p.law.mass(i);
                        if(w<=0)continue;
                        auto xy=e.axes.at(j,.5f*(p.x[i]+p.x[i+1])).p;
                        if(zones.offset(at(xy),utc)==offset)mass+=w;
                    }
                }
                if(mass>=.975f*law.total)displayZone=candidate;
            }
        }
        return displayZone>=0?displayZone:confirmed;
    }
    bool ready()const{return count!=0;}
    bool inferred()const{return ready() && paths[0].legs[0].inferred();}
    unsigned branches()const{return count;}
    float primaryWeight()const{return count==2?odds.primary():count==1?1.f:0.f;}
    Branch& active(){return paths[preferred()];}
    Branch& branch(unsigned i){return paths[i];}
    void relativeGain(int first,int second){
        if(count==2 && ((paths[0].anchor.fix.utc && paths[1].anchor.fix.utc) ||
                        (paths[0].trip.fromCall() && paths[1].trip.fromCall())))
            odds.updateLogOdds((first-second)/600.f);
    }
    const StopName* stop(int i)const{return unsigned(i)<n?&stops[i]:nullptr;}
    ridebook::Forecast forecast(uint32_t now){
        return ready()?active().query(now).estimate.point:ridebook::Forecast{};
    }
    float height(float chain)const{
        if(!count || !(chain>=0))return NAN;
        auto& b=paths[preferred()];auto anchors=b.tt.anchors;
        if(chain>anchors[n-1].chain)return NAN;
        unsigned i=0;
        while(i+2<n && chain>=anchors[i+1].chain)++i;
        auto& l=b.legs[i];
        return b.context.height(i,l.startCm()+std::min(l.lengthCm(),uint32_t((chain-anchors[i].chain)*100+.5f)));
    }
    void prepare(RideFiles files,RideLookup& search,const CardTrain& t,bool identified,bool opened=false,
                 bool trafficTrial=false){
        if(identified && covers(t))return;
        if(!identified || !t.departure || t.next.utc<=t.departure || t.source>=RideRefs::Tables ||
           !files.refs || !files.open || !files.refs->curves[t.source].bytes){clear();return;}
        clear();source=t.source;
        if(!opened && !search.begin(files))return;
        MapBytes f;auto& layer=files.refs->curves[source];
        if(!files.open(files.ctx,2,layer,f) || f.len!=layer.bytes)return;
        auto get=[&](uint32_t page,uint8_t* out){return page<f.len/4096 && f.get(page*4096,out,4096);};
        uint8_t edition[32],digest[32],flags;
        if(!search.identity(source,edition,digest) || !route.open(get,f.len,edition,digest))return;
        auto& a=paths[0];auto& b=paths[1];
        unsigned used=0,branches=1,length=0;
        for(unsigned i=0;i<=Legs && t.match.at.seq+i<t.run.count;++i){
            uint32_t station;
            if(!search.readCall(t,i,stops[i],calls[i],station))break;
            auto xy=RailChart::point(stops[i].lon,stops[i].lat);
            ridebook::Anchor at{station,0,xy.x,xy.y};
            if(i){
                auto j=i-1;auto& leg=a.legs[j];unsigned taken;
                if(calls[j].departure>=calls[i].arrival ||
                   route.leg(get,t.run,t.match.at.seq+j,leg,flags)!=sd::PathStatus::Ok ||
                   (j && leg.startsWindow()) ||
                   !route.retain(get,leg,a.points+used,Vertices-used,taken))break;
                used+=taken;
                if(leg.paired()){
                    // Two independent forks would need four axes. End this
                    // read before the second fork and refill at a later call.
                    if(branches==2 || !route.alternative(get,leg,b.legs[j]) ||
                       !route.retain(get,b.legs[j],b.points))break;
                    auto p=route.shorterPrior();auto x=leg.lengthCm(),y=b.legs[j].lengthCm();
                    odds.start(x==y?.5f:x<y?p:1-p);branches=2;
                }else b.legs[j]=leg; // Shared chords have a single owner.
            }
            for(auto& branch:paths){
                if(i)at.chain=branch.tt.anchors[i-1].chain+.01f*branch.legs[i-1].lengthCm();
                branch.tt.anchors[i]=at;
            }
            if(!(calls[i].flags&2))length=i+1;
        }
        if(length<2 || calls[0].departure!=t.departure)return;
        call=t.match.at;memcpy(label,t.label,sizeof(label));
        auto key=t.key();
        bool extra=context.open(files,source);
        for(unsigned i=0;i<branches;++i){
            auto& b=paths[i];
            uint64_t id=(uint64_t(key.date)<<32)|uint32_t(key.run);
            bool loaded=extra && b.context.calls(context,t.run.first+call.seq,b.tt.anchors,length,
                                                  paths[0].legs,b.legs,key,id) &&
                b.profile.build(b.tt.anchors,length,scratch,[&](unsigned j,auto emit){
                    auto& l=b.legs[j];
                    return b.context.profile(context,j,l,emit) && (!l.inferred() || route.profile(get,l,emit));
                });
            if(!loaded){
                b.context.clear();
                if(!b.profile.load(route,get,b.legs,b.tt.anchors,length,scratch))return;
            }
            if(!b.tt.bind(key,label,calls,length,id,b.profile.speeds(),b.context.tracks()))return;
            b.start(key,trafficTrial);
        }
        count=branches;n=length;
    }
    // A station observation sets the service clock, never a receiver fix.
    bool seed(ridebook::StationHint h){
        if(!count || !h.utcMs || h.call>=n || !h.delay.valid())return false;
        h.line=0;h.board=0;h.end=n-1;h.lag=h.delay.quantile(.5f);
        for(unsigned i=0;i<count;++i){
            auto& b=paths[i];h.key=b.trip.selected;
            b.trip.pin(h.key,h);b.fusion.reset();
        }
        return true;
    }
    void observe(const sd::ReceiverEpoch& fix){
        if(!count || fix.utc<=last || fix.utc>UINT32_MAX || !(fix.sigmaM>=0 && std::isfinite(fix.sigmaM)) ||
           !paths[0].tt.covers(uint32_t(fix.utc)) || fix.lat< -9000000 || fix.lat>9000000 ||
           fix.lon< -18000000 || fix.lon>18000000)return;
        float power=last?noise.power(float(fix.utc-last)):1;
        last=fix.utc;
        // The retained epochs stay in the ride history. Replaying a fix
        // from the previous train cannot move a newer station observation.
        if(paths[0].trip.fromCall() && paths[0].trip.hint.replacesPosition(fix.utc))return;
        auto d=update(0,fix,power);
        if(count==2){
            auto e=update(1,fix,power);
            // Either compare the two integrated observations or, on a cold
            // start, the two route projections. Never multiply both scores.
            if(std::isfinite(d.logMass) && std::isfinite(e.logMass))
                odds.updateLogOdds(d.logMass-e.logMass);
            else odds.observe(fix.utc,d.nearest,e.nearest,fix.sigmaM);
        }
    }
    void condition(const ridebook::RailRadio& rf,uint32_t now){
        // The same samples update phase, position and the odds between
        // physical routes. Only add the change in marginal likelihood.
        int gain[2]={};
        for(unsigned i=0;i<count;++i){
            auto& b=paths[i];auto& joint=b.trip.joint;
            if((!b.anchor.fix.utc && !b.trip.fromCall()) || !b.profile.portals().count(0))continue;
            auto before=joint.find(b.trip.selected);
            int old=before && joint.fix==b.anchor.fix.utc?before->gain:0;
            ridebook::RailFusion::condition(b.tt,b.trip,b.anchor,now,rf,b.profile.portals(),b.fusion.tuning());
            if(auto p=joint.find(b.trip.selected))gain[i]=p->gain-old;
        }
        relativeGain(gain[0],gain[1]);
    }
    field::Pose trace(field::Axis axis,float shift,float* reached=nullptr)const{
        if(unsigned(axis.id)>=count)return {{},{},0,-1,field::Free};
        auto& b=paths[axis.id];auto points=b.tt.anchors;
        float at=std::clamp(axis.s+shift,0.f,points[n-1].chain);
        if(reached)*reached=at-axis.s;
        unsigned i=0;while(i+2<n && at>=points[i+1].chain)++i;
        auto& leg=b.legs[i];
        auto cm=std::min(uint32_t((at-points[i].chain)*100+.5f),leg.lengthCm());
        auto chord=leg.chord(cm);
        if(!chord)return {{},{},0,-1,field::Free};
        auto& first=chord[0];auto& next=chord[1];
        auto from=RailChart::fine(first.x,first.y),delta=RailChart::fine(next.x,next.y)-from;
        auto xy=from+delta*(float(leg.startCm()+cm-first.cm)/(next.cm-first.cm));
        return {xy,delta*(1/std::max(.01f,field::norm(delta))),0,axis.id,field::Coasting};
    }
    bool position(MapEstimate& e,ridebook::PositionDensity& d,uint32_t now){
        if(!ready())return false;
        unsigned k=preferred();auto& b=paths[k];
        auto q=b.query(now);
        if(!q.valid())return false;
        // The median is conditional on the more likely physical alignment.
        // Preserve the actual phase cells, including all atoms at platforms.
        auto& law=*q.density;
        d.clear();d.total=law.total;d.n=law.n;d.partial=law.partial;
        d.tracks=law.tracks;d.crossFix=law.crossFix;d.measuredStop=law.measuredStop;
        std::copy_n(law.paths,d.n,d.paths);
        auto project=[&](float s,int,float v,field::State state){
            auto pose=trace({int(k),1,0},s);pose.v=v;pose.state=state;return pose;
        };
        e.service(q.estimate,&d,true,b.anchor.fix.utc && now-b.anchor.at<=3000,true,project);
        if(!e.visible())return false;
        e.source="card-route";
        e.axes.graph=this;
        e.axes.trace=[](const void* ctx,field::Axis a,float s,float* reached){
            return static_cast<const CardPassage*>(ctx)->trace(a,s,reached);};
        static_assert(field::BeamSize>=4); // pinned run: two phases on each of two paths
        for(unsigned j=0;j<d.n;++j){
            e.axes.origin[j]={int(k),1,0};e.axes.cover[j]=&b.profile.portals();
        }
        if(count==2){
            auto other=paths[k^1].query(now);
            if(other.valid()){
                auto& alt=*other.density;
                e.axes.otherTracks=alt.tracks;e.axes.otherStop=alt.measuredStop;e.axes.otherFix=alt.crossFix;
                // The two routes can have very different lengths. Give the
                // profile a common reference at the same progress between calls.
                auto a=b.tt.anchors,c=paths[k^1].tt.anchors;
                unsigned leg=0;
                while(leg+2<n && e.loc.s>=a[leg+1].chain)++leg;
                float length=a[leg+1].chain-a[leg].chain;
                float fraction=length>0?(e.loc.s-a[leg].chain)/length:0;
                e.axes.otherCentre=c[leg].chain+fraction*(c[leg+1].chain-c[leg].chain);
                float w=k?1-primaryWeight():primaryWeight();
                for(unsigned j=0;j<d.n;++j)d.paths[j].mass*=w/d.total;
                for(unsigned j=0;j<alt.n;++j){
                    e.axes.origin[d.n]={int(k^1),1,0};
                    e.axes.cover[d.n]=&paths[k^1].profile.portals();
                    d.paths[d.n]=alt.paths[j];d.paths[d.n++].mass*=(1-w)/alt.total;
                }
                d.total=1;d.partial|=alt.partial;
                e.train.trackProbability*=w;
                e.train.meanSpeed=w*e.train.meanSpeed+(1-w)*other.estimate.meanSpeed;
                e.speedKnown=e.train.speedKnown=e.speedKnown && other.estimate.speedKnown &&
                    fabsf(e.pose.v-other.estimate.point.speed)<=std::max(6.f,.30f*e.pose.v);
            }
        }
        return true;
    }
    bool ahead(field::Pose& pose,uint32_t now){
        if(!ready())return false;
        auto& b=active();
        if(!b.query(now).valid())return false;
        auto p=b.fusion.ahead(b.tt,b.trip,b.anchor,now,25000);
        if(!p.ok)return false;
        pose=trace({int(preferred()),1,0},p.chain);pose.v=p.speed;return true;
    }
};
}
