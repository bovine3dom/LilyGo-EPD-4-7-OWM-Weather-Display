// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>

namespace badge {
struct UsbCommand {
    static constexpr int Battery=256; // Separate from the receiver's !fix command.
    static constexpr int CardSleep=257,Endurance=258,Import=259,Windows=260,CacheCheck=261,Slices=262,PackTrial=263,MotionBuild=264,DrivePage=265,DriveProbe=266;
    int key=0;
    uint32_t value=0,file=0,first=0;
};

// A host can send console text back as the USB port opens. Validate the
// complete burst before dispatch. Treat overflow and its suffix as one error.
class UsbInput {
    char bytes[21+2]{}; // longest request plus optional CR LF
    unsigned used=0;
    uint32_t last=0;
    bool decimal(unsigned from,unsigned length,uint32_t& result)const{
        for(unsigned i=from;i<from+length;++i){
            unsigned digit=bytes[i]-'0';
            if(digit>9 || result>(UINT32_MAX-digit)/10)return false;
            result=result*10+digit;
        }
        return true;
    }
    bool hex(unsigned from,uint32_t& result)const{
        result=0;
        for(unsigned i=from;i<from+8;++i){
            char v=bytes[i];if(!((v>='0' && v<='9') || (v>='A' && v<='F')))return false;
            result=result*16+(v<='9'?v-'0':v-'A'+10);
        }
        return true;
    }
    UsbCommand parse(unsigned n)const{
        if(n>sizeof(bytes))return {};
        if(n && bytes[n-1]=='\n')--n;
        if(n && bytes[n-1]=='\r')--n;
        UsbCommand c{bytes[0]};
        if(n==1 && ((c.key>='a' && c.key<='z') || (c.key>='A' && c.key<='Z') || c.key=='?'))return c;
        if(n==11 && c.key=='@' && (bytes[1]=='1' || bytes[1]=='2') && decimal(1,10,c.value))return c;
        if(n==21 && c.key=='!' && bytes[1]=='j' && decimal(2,3,c.first) && c.first<800 && c.first%100 &&
            hex(5,c.file) && c.file && hex(13,c.value)){
            c.key=UsbCommand::Import;return c;
        }
        if(n==21 && c.key=='#' && decimal(1,10,c.value) && decimal(11,5,c.file) && decimal(16,5,c.first))return c;
        if(n==5 && c.key=='!' && bytes[1]=='d' && bytes[2]=='r' && bytes[3]=='i' && bytes[4]=='v')
            return {UsbCommand::DrivePage};
#ifdef H752_USB_PROBE
        if(n==5 && c.key=='!' && bytes[1]=='d' && bytes[2]=='i' && bytes[3]=='s' && bytes[4]=='k')
            return {UsbCommand::DriveProbe};
#endif
        if(n==5 && c.key=='!' && bytes[1]=='l' && bytes[2]=='z' && bytes[3]=='4' &&
           (bytes[4]=='a' || bytes[4]=='?' || bytes[4]=='x' || (bytes[4]>='0' && bytes[4]<='4')))
            return {UsbCommand::MotionBuild,unsigned(bytes[4])};
        if(n==5 && c.key=='!' && bytes[1]=='p' && bytes[2]=='a' && bytes[3]=='c' && bytes[4]=='k')
            return {UsbCommand::PackTrial};
        if(n==5 && c.key=='!' && bytes[1]=='p' && bytes[2]=='e' && bytes[3]=='e' && bytes[4]=='k')
            return {UsbCommand::CacheCheck};
        if(n==5 && c.key=='!' && bytes[1]=='s' && bytes[2]=='t' && bytes[3]=='e' && bytes[4]=='p')
            return {UsbCommand::Slices};
        if(n==5 && c.key=='!' && bytes[1]=='w' && bytes[2]=='i' && bytes[3]=='n' && (bytes[4]=='0' || bytes[4]=='2' || bytes[4]=='6'))
            return {UsbCommand::Windows,unsigned(bytes[4]-'0')};
        if(n==5 && c.key=='!' && bytes[1]=='s' && bytes[2]=='d' && decimal(3,2,c.value) && c.value>=1 && c.value<=18)
            return {UsbCommand::CardSleep,c.value};
        if(n==5 && c.key=='!' && bytes[1]=='e' && bytes[2]=='c' && bytes[3]=='o' && (bytes[4]=='1' || bytes[4]=='2'))
            return {UsbCommand::Endurance,unsigned(bytes[4]-'0')};
        if(n==5 && c.key=='!' && bytes[1]=='b' && bytes[2]=='a' && bytes[3]=='t' && bytes[4]>='1' && bytes[4]<='4')
            return {UsbCommand::Battery,unsigned(bytes[4]-'0')};
        if(n==5 && c.key=='!' && bytes[1]=='f' && bytes[2]=='i' && bytes[3]=='x' && bytes[4]>='1' && bytes[4]<='4'){
            c.value=bytes[4]-'0';return c;
        }
        return {};
    }
public:
    uint32_t dropped=0;
    template<class Port> UsbCommand poll(Port& port,uint32_t now){
        int pending=port.available();
        if(pending>0){
            for(int i=0;i<pending && i<256;++i){
                int c=port.read();if(c<0)break;
                if(used<sizeof(bytes))bytes[used]=char(c);
                if(used<=sizeof(bytes))++used;
            }
            last=now;return {};
        }
        if(!used || now-last<20)return {};
        // The profile commands can span several USB packets.
        unsigned expected=bytes[0]=='#' || (bytes[0]=='!' && bytes[1]=='j')?21:bytes[0]=='@'?11:bytes[0]=='!'?5:1;
        if(used<expected && now-last<500)return {};
        auto c=parse(used);used=0;
        if(!c.key)++dropped;
        return c;
    }
};
}
