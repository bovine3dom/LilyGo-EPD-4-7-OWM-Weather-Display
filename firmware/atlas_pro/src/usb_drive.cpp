// SPDX-License-Identifier: GPL-3.0-only
#ifdef H752_EUROPE
#include "usb_drive.h"
#include "usb_sectors.h"
#include <Arduino.h>
#include <SPI.h>
#include <sd_diskio.h>
#include <ff.h>
#include <diskio_impl.h>
#include <esp32-hal-tinyusb.h>
#include <soc/rtc_cntl_struct.h>
#include <soc/usb_serial_jtag_struct.h>
#include <atomic>

namespace {
struct Disk {
    BYTE raw=0xff;
    bool read(uint32_t at,uint8_t* b,unsigned n){return disk_read(raw,b,at,n)==RES_OK;}
    bool write(uint32_t at,const uint8_t* b,unsigned n){return disk_write(raw,b,at,n)==RES_OK;}
    bool sync(){return disk_ioctl(raw,CTRL_SYNC,nullptr)==RES_OK;}
    void close(){
        if(raw!=0xff)sdcard_uninit(raw);
        raw=0xff;digitalWrite(12,HIGH);digitalWrite(46,HIGH);SPI.end();
    }
} disk;
badge::card::UsbSectors media;
// One USB task services the LUN. The application task can also request
// shutdown on cable removal. Drain the active operation before closing SPI.
enum State {Ready,Busy,Removed};
std::atomic<State> state{Removed};
bool acquire(){
    State expected=Ready;
    return state.compare_exchange_strong(expected,Busy);
}
bool present(uint8_t lun){
    if(!lun && state!=Removed)return true;
    tud_msc_set_sense(lun,0x02,0x3a,0); // medium absent
    return false;
}
int32_t transfer(uint8_t lun,bool write,uint32_t lba,uint32_t offset,void* data,uint32_t size){
    if(!present(lun) || !acquire())return -1;
    bool ok=size<=CONFIG_TINYUSB_MSC_BUFSIZE && media.transfer(disk,write,lba,offset,data,size);
    state=Ready;
    if(ok)return size;
    if(write && !media.writable)tud_msc_set_sense(lun,0x07,0x27,0);
    else tud_msc_set_sense(lun,0x03,write?0x0c:0x11,0);
    return -1;
}
bool synchronize(uint8_t lun,bool eject){
    if(!present(lun) || !acquire())return false;
    bool ok=disk.sync();
    state=ok && eject?Removed:Ready;
    if(!ok)tud_msc_set_sense(lun,0x03,0x0c,0);
    return ok;
}
uint16_t describe(uint8_t* dst,uint8_t* itf){
    uint8_t ep=tinyusb_get_free_duplex_endpoint();
    if(!ep)return 0;
    const uint8_t data[]={TUD_MSC_DESCRIPTOR(*itf,0,ep,uint8_t(ep|0x80),64)};
    ++*itf;memcpy(dst,data,sizeof(data));return sizeof(data);
}
}
extern "C" {
void tud_msc_inquiry_cb(uint8_t,uint8_t vendor[8],uint8_t product[16],uint8_t rev[4]){
    memcpy(vendor,"LilyGo  ",8);memcpy(product,"Rail Atlas SD   ",16);memcpy(rev,"1.00",4);
}
bool tud_msc_test_unit_ready_cb(uint8_t lun){return present(lun);}
void tud_msc_capacity_cb(uint8_t lun,uint32_t* count,uint16_t* bytes){
    *count=present(lun)?media.sectors:0;*bytes=media.Block;
}
bool tud_msc_is_writable_cb(uint8_t lun){return present(lun) && media.writable;}
bool tud_msc_start_stop_cb(uint8_t lun,uint8_t,bool start,bool loadEject){
    return start?present(lun):synchronize(lun,loadEject);
}
int32_t tud_msc_read10_cb(uint8_t lun,uint32_t lba,uint32_t offset,void* data,uint32_t size){
    return transfer(lun,false,lba,offset,data,size);
}
int32_t tud_msc_write10_cb(uint8_t lun,uint32_t lba,uint32_t offset,uint8_t* data,uint32_t size){
    return transfer(lun,true,lba,offset,data,size);
}
int32_t tud_msc_scsi_cb(uint8_t lun,const uint8_t cmd[16],void*,uint16_t){
    if(cmd[0]==0x35)return synchronize(lun,false)?0:-1; // SYNCHRONIZE CACHE (10)
    if(cmd[0]==0x1e)return present(lun)?0:-1; // PREVENT/ALLOW MEDIUM REMOVAL
    tud_msc_set_sense(lun,0x05,0x20,0);return -1;
}
}

namespace badge::drive {
bool open(bool writable){
    digitalWrite(46,HIGH);pinMode(46,OUTPUT);digitalWrite(12,HIGH);pinMode(12,OUTPUT);SPI.begin(14,21,13);
    disk.raw=sdcard_init(12,&SPI,4000000);
    if(disk.raw!=0xff && !(disk_initialize(disk.raw)&(STA_NOINIT|STA_NODISK|(writable?STA_PROTECT:0)))){
        media.sectors=sdcard_num_sectors(disk.raw);
        if(card::rideVolume(media.sectors,[](uint32_t at,uint8_t* b){return disk.read(at,b,1);},media.volume)){
            media.writable=writable;state=Ready;return true;
        }
    }
    disk.close();return false;
}
bool start(){
    tinyusb_device_config_t cfg{};
    cfg.vid=USB_ESPRESSIF_VID;cfg.pid=0x0002;cfg.usb_version=0x0200;cfg.fw_version=0x0100;
    cfg.product_name="Rail Atlas SD";cfg.manufacturer_name="LilyGo";
    cfg.usb_attributes=TUSB_DESC_CONFIG_ATT_SELF_POWERED;cfg.usb_power_ma=500;
    return tinyusb_enable_interface(USB_INTERFACE_MSC,TUD_MSC_DESC_LEN,describe)==ESP_OK && tinyusb_init(&cfg)==ESP_OK;
}
bool ejected(){return state==Removed;}
[[noreturn]] void finish(){
    while(!ejected() && !acquire())delay(1);
    state=Removed;
    disk.sync();disk.close();
    delay(350); // Let the host receive the eject status.
    if(tud_inited())tud_disconnect();
    delay(250);
    // Return the S3's shared internal PHY to the hardware serial controller.
    USB_SERIAL_JTAG.conf0.phy_sel=0;USB_SERIAL_JTAG.conf0.pad_pull_override=0;
    USB_SERIAL_JTAG.conf0.dp_pullup=1;USB_SERIAL_JTAG.conf0.usb_pad_enable=1;
    RTCCNTL.usb_conf.sw_hw_usb_phy_sel=1;RTCCNTL.usb_conf.sw_usb_phy_sel=0;
    esp_restart(); // Drop all file handles, atlas offsets and cached pages.
}
}
#endif
