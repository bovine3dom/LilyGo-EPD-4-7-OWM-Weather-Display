// SPDX-License-Identifier: GPL-3.0-only
// H752-01. Read two named ride sessions while the SD rail is already on.
// The SPI command set is limited to SDHC initialisation, CSD and block reads.
#include <stdint.h>
#include "soc/io_mux_reg.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/usb_serial_jtag_reg.h"
extern void ets_delay_us(uint32_t),ets_set_user_start(void*),software_reset(void);
enum {CS=1u<<12,MOSI=1u<<13,CLK=1u<<14,MISO=1u<<21,LORA=1u<<(46-32)};
static void pins(void){
    REG_WRITE(GPIO_OUT1_W1TS_REG,LORA);REG_WRITE(GPIO_OUT_W1TS_REG,CS|MOSI);
    REG_WRITE(GPIO_OUT_W1TC_REG,CLK);
    REG_WRITE(GPIO_ENABLE_W1TC_REG,MISO);
    REG_WRITE(GPIO_ENABLE1_W1TS_REG,LORA);REG_WRITE(GPIO_ENABLE_W1TS_REG,CS|MOSI|CLK);
#define OUT(pin) do{REG_WRITE(GPIO_FUNC##pin##_OUT_SEL_CFG_REG,SIG_GPIO_OUT_IDX); \
    PIN_FUNC_SELECT(IO_MUX_GPIO##pin##_REG,PIN_FUNC_GPIO);}while(0)
    OUT(46);OUT(12);OUT(13);OUT(14);
    PIN_FUNC_SELECT(IO_MUX_GPIO21_REG,PIN_FUNC_GPIO);
    PIN_INPUT_ENABLE(IO_MUX_GPIO21_REG);PIN_PULLUP_EN(IO_MUX_GPIO21_REG);
}
static unsigned slow;
static uint8_t exchange(uint8_t v){
    uint8_t r=0;
    for(int i=0;i<8;i++){
        if(v&128)REG_WRITE(GPIO_OUT_W1TS_REG,MOSI);
        else REG_WRITE(GPIO_OUT_W1TC_REG,MOSI);
        if(slow)ets_delay_us(2);
        REG_WRITE(GPIO_OUT_W1TS_REG,CLK);
        if(slow)ets_delay_us(2);
        r=(r<<1)|!!(REG_READ(GPIO_IN_REG)&MISO);
        REG_WRITE(GPIO_OUT_W1TC_REG,CLK);v<<=1;
    }
    return r;
}
static void release(void){REG_WRITE(GPIO_OUT_W1TS_REG,CS);exchange(255);}
static unsigned command(unsigned cmd,uint32_t arg){
    REG_WRITE(GPIO_OUT_W1TC_REG,CS);
    for(unsigned wait=0;exchange(255)!=255;wait++)if(wait==128)return 255;
    uint8_t b[]={64|cmd,arg>>24,arg>>16,arg>>8,arg},crc=0;
    for(unsigned i=0;i<5;i++){
        uint8_t x=b[i];exchange(x);
        for(int j=0;j<8;j++){
            crc<<=1;if((crc^x)&128)crc^=9;
            x<<=1;
        }
    }
    exchange((crc<<1)|1);
    for(int i=0;i<16;i++){unsigned v=exchange(255);if(!(v&128))return v;}
    return 255;
}
static uint32_t response(void){
    uint32_t v=0;for(int i=0;i<4;i++)v=(v<<8)|exchange(255);
    return v;
}
static int payload(uint8_t* b,unsigned n){
    uint8_t token=255;uint16_t crc=0;
    for(unsigned k=0;k<32768 && token==255;k++)token=exchange(255);
    if(token!=0xfe)return 0;
    for(unsigned i=0;i<n;i++){
        b[i]=exchange(255);crc^=(uint16_t)b[i]<<8;
        for(int j=0;j<8;j++)crc=(crc<<1)^((crc&0x8000)?0x1021:0);
    }
    uint16_t hi=exchange(255);
    return crc==((hi<<8)|exchange(255));
}
static uint32_t capacity(void){
    slow=1;
    for(int i=0;i<20;i++)exchange(255);
    unsigned r=255;
    for(int i=0;i<5 && r!=1;i++){r=command(0,0);release();ets_delay_us(1000);}
    if(r!=1 || command(8,0x1aa)!=1 || (response()&0xfff)!=0x1aa)return 0;
    release();
    for(int i=0;i<500;i++){
        r=command(55,0);release();if(r>1)return 0;
        r=command(41,0x40000000);release();if(!r)break;
        if(r!=1)return 0;
        ets_delay_us(2000);
    }
    if(r || command(58,0) || (response()&0xc0000000)!=0xc0000000)return 0;
    release();slow=0;
    uint8_t csd[16];
    if(command(9,0) || !payload(csd,16) || (csd[0]>>6)!=1)return 0;
    release();
    return (1u+((csd[7]&63u)<<16)+(csd[8]<<8)+csd[9])<<10;
}
static int sector(uint32_t address,uint8_t* out){
    for(int j=0;j<3;j++){
        int ok=!command(17,address) && payload(out,512);
        release();if(ok)return 1;
    }
    return 0;
}
// Flush short packets as well. If the cable goes away, return to the field application.
static int send_bytes(const uint8_t* b,unsigned n){
    while(n){unsigned wait=0;while(!(REG_READ(USB_SERIAL_JTAG_EP1_CONF_REG)&USB_SERIAL_JTAG_SERIAL_IN_EP_DATA_FREE)){
            if(++wait>3000)return 0;
            ets_delay_us(100);}
        unsigned z=n<48?n:48;for(unsigned i=0;i<z;i++)REG_WRITE(USB_SERIAL_JTAG_EP1_REG,*b++);
        REG_WRITE(USB_SERIAL_JTAG_EP1_CONF_REG,USB_SERIAL_JTAG_WR_DONE);n-=z;
    }return 1;
}
#include "ride_files.h"
static unsigned copy_sessions(void){
    uint32_t n=capacity(),folder;
    if(!n)return 1;
    if(!volume(n))return 2;
    if(lookup(root,"FIELDLOG   ",&folder,0)!=1)return 3;
#ifdef RIDE_WINDOW
    uint32_t ids[RideLimit];
    unsigned count=ride_window(folder,FIRST_BOOT,SECOND_BOOT,ids);
    if(!count)return 6;
    for(unsigned i=0;i<count;++i)if(ride_session(folder,ids[i])<0)return 7;
#else
    if(ride_session(folder,FIRST_BOOT)<0)return 4;
    if(SECOND_BOOT && ride_session(folder,SECOND_BOOT)<0)return 5;
#endif
    return 0;
}
void stub_main(void){
    ets_delay_us(1);ets_set_user_start(0);
    REG_WRITE(RTC_CNTL_WDTWPROTECT_REG,0x50d83aa1);REG_WRITE(RTC_CNTL_WDTCONFIG0_REG,0);
    REG_WRITE(RTC_CNTL_WDTWPROTECT_REG,0);ets_delay_us(300000);
#ifdef RIDE_WINDOW
    const char* magic="H752RID2";
#else
    const char* magic="H752RID1";
#endif
    if(send_bytes((const uint8_t*)magic,8)){
        pins();uint32_t end[]={0,0,copy_sessions()};
        release();send_bytes((const uint8_t*)end,sizeof(end));
    }
    ets_delay_us(100000);REG_CLR_BIT(RTC_CNTL_OPTION1_REG,RTC_CNTL_FORCE_DOWNLOAD_BOOT);software_reset();
}
