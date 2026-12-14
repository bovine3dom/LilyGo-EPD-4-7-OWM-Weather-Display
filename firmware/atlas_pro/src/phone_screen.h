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
    bool controls()const{return state!=Compare && state!=Search && state!=Bonding && state!=Forget;}
    template<class Ink> void paint(Ink& c)const{
        header(c,"Bluetooth");
        const char* heading=linked?"Phone paired":"Pair a phone";
        const char* help=linked?"Start Assist in Rail Sidecar.":"Open Rail Sidecar on your phone.";
        const char* left=linked?"Forget":"Back";
        const char* right=linked?"Sync clock":"Pair";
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
        case ClockOnly:heading="Clock only";help="Waiting for a recent GPS fix.";break;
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
