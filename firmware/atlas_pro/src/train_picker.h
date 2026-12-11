// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/ridebook/ride_session.hpp"
namespace badge {
struct TrainPicker {
    ridebook::TrainList list;ridebook::TrainList::Item after;ridebook::RunKey pinned;
    uint32_t revision=0;bool fresh=false,available=false;
    void focusSuggestion(const ridebook::RideSession& s,unsigned& sheet)const{
        auto k=s.displayTrain();if(k.run<0)k=list.service.guess;
        for(unsigned j=0;j<list.n;++j)if(ridebook::sameRun(k,list.items[j].key)){sheet=j+offset();break;}
    }
    unsigned offset()const{return 1+unsigned(pinned.run>=0);}
    bool due(const ridebook::RideSession& s,uint32_t now)const{
        return revision!=s.revision || fresh!=bool(s.freshPosition(now).utc) || available!=bool(s.pickerPosition(now).utc) || !ridebook::sameRun(pinned,s.selected);
    }
    bool update(const ridebook::Timetable& tt,const ridebook::RideSession& s,uint32_t now,unsigned& sheet,bool start=false){
        unsigned i=sheet%list.rows(pinned.run>=0),base=offset();ridebook::RunKey focus;
        if(!start && i>=base && i<base+list.n)focus=list.items[i-base].key;
        if(start)after={};
        auto next=s.choices(tt,now,after);
        if(!next.n && after.key.run>=0){after={};next=s.choices(tt,now);}
        if(s.reference().run<0 && s.displayTrain().run>=0)next.service.guess=s.displayTrain();
        bool fix=bool(s.freshPosition(now).utc);
        bool changed=start || fresh!=fix || !ridebook::sameRun(pinned,s.selected) ||
            list.n!=next.n || list.total!=next.total || list.skipped!=next.skipped || !ridebook::sameRun(list.service.guess,next.service.guess);
        if(!changed)for(unsigned j=0;j<next.n;++j)changed|=!ridebook::sameRun(next.items[j].key,list.items[j].key) ||
            next.items[j].minutes!=list.items[j].minutes;
        if(changed){
            sheet=0;
            if(!start && i==1 && pinned.run>=0 && s.selected.run>=0)sheet=1;
            for(unsigned j=0;j<next.n;++j)if(ridebook::sameRun(focus,next.items[j].key))sheet=j+1+unsigned(s.selected.run>=0);
        }
        list=next;pinned=s.selected;fresh=fix;available=bool(s.pickerPosition(now).utc);revision=s.revision;return changed;
    }
    // Return true to close the picker. Bind a held row to its run and date. Validate it at release.
    bool select(const ridebook::Timetable& tt,ridebook::RideSession& s,uint32_t now,unsigned& sheet){
        unsigned i=sheet%list.rows(pinned.run>=0),base=offset();
        if(!i)return true;
        if(i<base)return s.useTrain(tt,{},now);
        if(i<base+list.n){
            if(s.useTrain(tt,list.items[i-base].key,now))return true;
            update(tt,s,now,sheet,true);return false;
        }
        after=list.more()?list.items[list.n-1]:ridebook::TrainList::Item{};sheet=0;
        update(tt,s,now,sheet);sheet=0;return false;
    }
};
}
