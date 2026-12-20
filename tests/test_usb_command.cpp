// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/usb_command.h"
#include <cassert>
#include <string>

int main(){
    struct Port {
        std::string data;
        int available()const{return int(data.size());}
        int read(){int b=(unsigned char)data.front();data.erase(0,1);return b;}
    } port;
    badge::UsbInput input;
    uint32_t t=UINT32_MAX-10;
    auto send=[&](const std::string& text){
        port.data=text;
        do{assert(!input.poll(port,t).key);++t;}while(port.available());
        assert(!input.poll(port,t+18).key);
        t+=19;
    };
    auto request=[&](std::string text){
        send(text);
        auto c=input.poll(port,t);
        assert(!input.poll(port,t+500).key);
        t+=501;return c;
    };
    assert(request("v").key=='v'); // wraps millis
    assert(request("b\r\n").key=='b' && request("?\n").key=='?');
    assert(request("B").key=='B' && request("S").key=='S');
    send("c");send("harge\r\na\r\n");assert(!input.poll(port,t).key);
    assert(!request("ATLAS portrait ready; live GPS default\r\n").key);
    assert(!request("cai\r\n").key && !request("b\ng\n").key);
    assert(!request(std::string(512,'a')+"c").key);
    assert(!request(std::string("b\0",2)).key);
    assert(input.dropped==6 && request("g").key=='g');

    send("@17973");assert(!input.poll(port,t+300).key);t+=310;
    auto clock=request("45640");
    assert(clock.key=='@' && clock.value==1797345640);
    assert(!request("@0179734564").key && !request("@1797345640c").key);
    assert(!request("@17973").key && request("c").key=='c');
    auto page=request("#42949672950000512345\r\n");
    assert(page.key=='#' && page.value==UINT32_MAX && page.file==5 && page.first==12345);
    assert(!request("#42949672960000512345").key && !request("#1234567890000x512345").key);
    assert(request("!driv").key==badge::UsbCommand::DrivePage);
    assert(!request("!drive").key && !request("!writ").key);
#ifdef H752_USB_PROBE
    assert(request("!disk").key==badge::UsbCommand::DriveProbe);
#else
    assert(!request("!disk").key);
#endif
    send("!pe");assert(request("ek\n").key==badge::UsbCommand::CacheCheck);
    assert(!request("!peekc").key && !request("!pek").key);
    assert(request("!step").key==badge::UsbCommand::Slices && !request("!steps").key);
    assert(request("!pack").key==badge::UsbCommand::PackTrial && !request("!packc").key);
    send("!lz");auto build=request("4a\r\n");
    assert(build.key==badge::UsbCommand::MotionBuild && build.value=='a');
    assert(request("!lz4?").value=='?' && request("!lz4x").value=='x' && request("!lz40").value=='0');
    assert(!request("!lz4ax").key && !request("!lz45").key && !request("!lz4").key);
    send("!wi");auto narrow=request("n2\r");
    assert(narrow.key==badge::UsbCommand::Windows && narrow.value==2);
    auto graph=request("!win0");
    assert(graph.key==badge::UsbCommand::Windows && graph.value==0);
    assert(request("!win6").value==6 && !request("!win3").key && !request("!win6c").key);
    send("!fi");auto fix=request("x4\r");
    assert(fix.key=='!' && fix.value==4);
    send("!ba");auto bat=request("t2\r\n");
    assert(bat.key==badge::UsbCommand::Battery && bat.value==2);
    send("!j501257");assert(!input.poll(port,t+140).key);t+=141;
    auto import=request("5B5EA1234567F\n");
    assert(import.key==badge::UsbCommand::Import && import.first==501 && import.file==0x2575b5ea && import.value==0x1234567f);
    assert(!request("!j8002575B5EA1234567F").key && !request("!j5012575B5EA1234567G").key);
    auto sd=request("!sd06");
    assert(sd.key==badge::UsbCommand::CardSleep && sd.value==6);
    for(unsigned i=10;i<=18;++i)assert(request("!sd"+std::to_string(i)).value==i);
    assert(!request("!sd00").key && !request("!sd19").key && !request("!sd06x").key && !request("!sd0x").key);
    assert(request("!bat4").value==4);
    assert(request("!eco1").key==badge::UsbCommand::Endurance && request("!eco2").value==2);
    assert(!request("!eco0").key && !request("!eco3").key && !request("!eco21").key);
    assert(!request("!bat0").key && !request("!bat5").key && !request("!bat1c").key);
    assert(!request("!fix5").key && !request("!fix1x").key && !request("!abc1").key);
}
