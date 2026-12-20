// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/usb_sectors.h"
#include "../firmware/atlas_pro/src/page_feedback.h"
#include <cassert>
#include <array>
using namespace badge;
struct Disk {
    std::array<uint8_t,16*512> bytes{};
    bool good=true,readable=true;
    unsigned reads=0,writes=0,flushes=0;
    bool read(unsigned at,uint8_t* p,unsigned n){
        assert(at+n<=16);++reads;if(!readable)return false;
        std::memcpy(p,bytes.data()+at*512,n*512);return true;
    }
    bool write(unsigned at,const uint8_t* p,unsigned n){
        assert(at>=2 && at+n<=15);++writes;
        std::memcpy(bytes.data()+at*512,p,n*512);return true;
    }
    bool sync(){++flushes;return good;}
};
static void sectors(){
    Disk d;
    for(unsigned i=0;i<d.bytes.size();++i)d.bytes[i]=i%251;
    auto original=d.bytes;
    card::UsbSectors usb{};usb.sectors=16;usb.volume={2,13,42};
    uint8_t packet[4096]{};
    assert(usb.transfer(d,false,0,0,packet,sizeof(packet)));
    assert(d.reads==1 && !std::memcmp(packet,original.data(),sizeof(packet)));
    assert(usb.transfer(d,false,0,4096,packet,sizeof(packet)));
    assert(d.reads==2 && !std::memcmp(packet,original.data()+4096,sizeof(packet)));
    assert(!usb.transfer(d,true,2,0,packet,sizeof(packet)));
    usb.writable=true;
    assert(!usb.transfer(d,true,1,511,packet,2)); // partition table or gap
    assert(!usb.transfer(d,true,14,511,packet,2)); // ends outside FAT32
    assert(!usb.transfer(d,true,UINT32_MAX,512,packet,1));
    assert(!usb.transfer(d,false,0,UINT32_MAX,packet,4096));
    assert(!usb.transfer(d,false,15,0,packet,513));
    assert(!usb.transfer(d,true,3,0,nullptr,512));
    assert(!usb.transfer(d,true,3,0,packet,0));
    assert(!d.flushes && !d.writes && d.bytes==original);
    // A sub-block write must retain both adjacent fragments.
    std::memset(packet,0x52,sizeof(packet));
    assert(usb.transfer(d,true,1,1023,packet,1801));
    std::memset(original.data()+1535,0x52,1801);
    assert(d.writes==3 && d.flushes==1 && d.bytes==original);
    assert(usb.transfer(d,true,1,3072,packet,sizeof(packet)));
    std::memset(original.data()+7*512,0x52,sizeof(packet));
    assert(d.writes==4 && d.flushes==2 && d.bytes==original);
    assert(usb.transfer(d,false,2,509,packet,1900));
    assert(!std::memcmp(packet,original.data()+1533,1900));
    d.readable=false;
    assert(!usb.transfer(d,true,2,125,packet,7) && d.writes==4);
    d.good=false;
    assert(!usb.transfer(d,true,2,0,packet,512) && d.flushes==3);
}
static void controls(){
    Navigation nav;nav.enter(View::Settings);nav.focus=Choice::Sources;
    nav.release(100,0);assert(nav.focus==Choice::UsbDrive);
    auto row=menuRow(unsigned(nav.focus)),prev=menuRow(unsigned(Choice::Sources));
    assert(row.y>prev.y+prev.h && row.y+row.h<924);
    assert(hit(nav.view,row.x+40,row.y+40,0,0).i==unsigned(nav.focus));
    assert(nextChoice(nav.view,nav.focus)==Choice::Phone);
    nav.release(800,1000);assert(nav.view==View::UsbDrive);
    HitPage p;p.view=nav.view;Point left{144,704},right{390,704};
    assert(p.at(left).tap==Tap::None && p.at(right).tap==Tap::None);
    assert(p.at({470,56}).tap==Tap::Menu && p.button(true).tap==Tap::Menu);
    p.canStart=true;
    assert(p.at(left).tap==Tap::UsbRead && p.at(right).tap==Tap::UsbWrite);
    assert(sameRect(p.border(p.at(left)),Keep) && sameRect(p.border(p.at(right)),SaveButton));
    assert(p.button(false).tap==Tap::Menu && p.button(true).tap==Tap::UsbRead);
    TapGesture tap;tap.contact(left,p.at(left),true);tap.contact(right,p.at(right),true);
    assert(tap.release().tap==Tap::None);
    nav.release(120,2000);assert(nav.view==View::Settings);
}
int main(){sectors();controls();}
