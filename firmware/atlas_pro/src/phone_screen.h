// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "phone_assist.h"
#include "trip_screens.h"

namespace badge::phone {
struct Panel {
    Screen state=Idle;
    bool linked=false,enabled=false;
    unsigned digits=0,edition=1;
    void change(Screen next,unsigned code=0){
        if(state==next && digits==code)return;
        state=next;digits=code;++edition;
    }
    bool controls()const{return state!=Compare && state!=Search && state!=SearchingGPS && state!=Bonding && state!=Forget;}
    template<class Ink> void paint(Ink& c)const{
        header(c,"Bluetooth");
        const char* heading=linked?"Phone paired":"Pair a phone";
        const char* help=linked?"Start Assist in Rail Sidecar.":"Open Rail Sidecar on your phone.";
        const char* left=linked?"Forget":"Back";
        const char* right=linked?"Sync clock":"Pair";
        char info[48];
        switch(state){
        case Search:heading=linked?"Looking for phone":"Rail S3";
            if(!linked)help="Tap Pair badge in Rail Sidecar.";
            left="Cancel";right=nullptr;break;
        case Bonding:heading="Connecting";help="Confirm on your phone.";left="Cancel";right=nullptr;break;
        case Compare:heading="Do the codes match?";help="Check the six digits on your phone.";
            left="Cancel";right="Match";break;
        case Forget:heading="Forget this phone?";help="Pair again to resume GPS assistance.";
            left="Cancel";right="Forget";break;
        case Error:heading="Link failed";help=linked?"Check Bluetooth on your phone.":"Check Bluetooth and try again.";break;
        case Timeout:heading="Timed out";break;
        case Located:heading="GPS fix received";help="The map has the new observation.";break;
        case ClockOnly:heading="Clock only";help="Check GPS status in Rail Sidecar.";break;
        case SearchingGPS:heading="Phone GPS";help="Looking for a fix...";
            left="Cancel";right=nullptr;break;
        case Miss:heading="Search finished";
            snprintf(info,sizeof info,"No GPS fix in %u s. Try open sky.",digits%100);help=info;break;
        case Coarse:heading="Weak GPS";
            snprintf(info,sizeof info,"Best: %u m. Need 60 m or less.",digits%100000);help=info;break;
        case Limited:heading="GPS limit reached";
            snprintf(info,sizeof info,"Try again at %02u:%02u (phone time).",digits/60%24,digits%60);help=info;break;
        case Reserve:heading="Low phone battery";help="Charge the phone to at least 15%.";break;
        case Disabled:heading="Phone GPS off";help="Turn on Location on the phone.";break;
        case Unavailable:heading="GPS unavailable";help="Check access in Rail Sidecar.";break;
        case Stale:heading="Old GPS fix";help="Try again with a view of the sky.";break;
        case Local:heading="Badge GPS in use";help="The badge has a recent fix.";break;
        case Received:heading="Clock synced";break;
        case Forgotten:heading="Phone removed";help="Forget Rail S3 on the phone too.";break;
        default:break;
        }
        c.text(32,158,32,heading);c.text(32,224,24,help);
        if(state==Compare){
            char code[8];snprintf(code,sizeof code,"%06u",digits%1000000);
            outline(c,{106,305,328,112});for(int i=0;i<6;++i){char digit[]={code[i],0};c.text(151+i*44,345,32,digit);}
        }else if(linked && controls()){
            if(enabled){outline(c,FixPhone);c.text(180,348,24,"Request GPS fix");}
            outline(c,AutoPhone);c.text(56,500,24,"GPS assistance");
            c.text(419,500,24,enabled?"On":"Off");
            c.text(32,574,16,enabled?"The badge asks for help when a fix is useful.":"The badge uses its own receiver.");
        }
        auto button=[&](HitRect r,const char* s){if(s){outline(c,r);c.text(r.x+(r.w-int(strlen(s))*12)/2,r.y+23,24,s);}};
        button(Keep,left);button(SaveButton,right);
    }
};
}
