// SPDX-License-Identifier: GPL-3.0-only
// H752-01, USB Serial/JTAG. Capture the GNSS UART independently of the field application.
// This fixed experiment uses RAM, USB, and the two GNSS UART pins. The expander retains its rail setting.
#include <stdint.h>
#include "soc/io_mux_reg.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/system_reg.h"
#include "soc/uart_reg.h"
#include "soc/usb_serial_jtag_reg.h"
extern void ets_delay_us(uint32_t),ets_set_user_start(void*),software_reset(void);
#if defined(FULL_TRIAL) || defined(ALIAS_TRIAL)
#define LONG_TRIAL
#define FAST_TRIAL
#define RESTORE_AT 20
#define HIGH_BAUD 115200
#define EXTRA 4
// Reserve the last 28 KiB for the two restore checks even if raw output starts.
static uint8_t capture[152*1024];
#ifdef ALIAS_TRIAL
#define MAGIC "H752WIRE6"
#define END_MS 73000
static const uint8_t when[]={2,5,6,7,10,13,15,17,19,24,25,27,29,32,34,52,53,55,57,59,61,62,63,66,67,68,70};
#else
#define MAGIC "H752WIRE5"
#define END_MS 168000
static const uint8_t when[]={2,5,6,7,10,13,15,17,20,22,80,81,84,87,89,147,148,150,152,154,156,157,158,161,162,163,165};
#endif
#else
#define HIGH_BAUD 38400
#define EXTRA 0
static uint8_t capture[65536];
#if defined(LEGACY_TRIAL)
// Reuse the verified baud change and the recovery sequence. At 9600
// baud even a single 1050-byte legacy MEAS frame takes over a second.
#define FAST_TRIAL
#define RESTORE_AT 16
static const uint8_t when[]={2,5,6,7,10,13,15,19,23,26,28,36,37,39,40,42,44,45,47,50,52,53,55};
#define END_MS 58000
#define MAGIC "H752WIRE4"
#elif defined(FAST_TRIAL)
#define RESTORE_AT 10
// Only the baud rate changes. Both rates are supported by the field application's receiver search.
static const uint8_t when[]={2,5,6,7,10,12,16,20,22,26,30,31,33,36,39,40,42};
#define END_MS 45000
#define MAGIC "H752WIRE3"
#elif defined(QUIET_TRIAL)
static const uint8_t when[]={3,6,8,11,14,16,19,23,26,34,36,38,46,48,51,55,57,61};
#define END_MS 64500
#define MAGIC "H752WIRE2"
#else
static const uint8_t when[]={3,6,9,13,17,25,33,40,47};
#define END_MS 54000
#define MAGIC "H752WIRE1"
#endif
#endif
static void uart_setup(void){
    REG_SET_BIT(SYSTEM_PERIP_CLK_EN0_REG,SYSTEM_UART_CLK_EN);REG_CLR_BIT(SYSTEM_PERIP_RST_EN0_REG,SYSTEM_UART_RST);
    PIN_FUNC_SELECT(IO_MUX_GPIO43_REG,FUNC_U0TXD_U0TXD);PIN_FUNC_SELECT(IO_MUX_GPIO44_REG,FUNC_U0RXD_U0RXD);PIN_INPUT_ENABLE(IO_MUX_GPIO44_REG);
    // XTAL 40 MHz / 2 / (2083 + 5/16), 9600 baud, 8N1. UART0 uses the direct IO_MUX after ROM reset.
    REG_WRITE(UART_CLK_CONF_REG(0),UART_RX_SCLK_EN|UART_TX_SCLK_EN|UART_SCLK_EN|(3<<UART_SCLK_SEL_S)|(1<<UART_SCLK_DIV_NUM_S));
    REG_WRITE(UART_CLKDIV_REG(0),2083|(5<<UART_CLKDIV_FRAG_S));
    uint32_t conf=UART_MEM_CLK_EN|(3<<UART_BIT_NUM_S)|(1<<UART_STOP_BIT_NUM_S);
    REG_WRITE(UART_CONF0_REG(0),conf|UART_TXFIFO_RST|UART_RXFIFO_RST);REG_WRITE(UART_CONF0_REG(0),conf);
    REG_SET_BIT(UART_ID_REG(0),UART_REG_UPDATE);REG_WRITE(UART_INT_ENA_REG(0),0);REG_WRITE(UART_INT_CLR_REG(0),~0u);
}
static void tx(uint8_t b){REG_WRITE(UART_FIFO_REG(0),b);}
static void packet(unsigned cl,unsigned id,int rate){
    unsigned n=rate>=0?4:0,g=n?6:cl,m=n?1:id;uint32_t sum=n+(g<<16)+(m<<24);
    tx(0xba);tx(0xce);tx(n);tx(0);tx(g);tx(m);
    if(n){tx(cl);tx(id);tx(rate);tx(rate>>8);sum+=((uint32_t)rate<<16)+(id<<8)+cl;}
    for(int k=0;k<4;k++)tx(sum>>(8*k));
}
#if defined(QUIET_TRIAL) || defined(FAST_TRIAL)
static uint32_t le(const uint8_t* b){return b[0]+(b[1]<<8)+((uint32_t)b[2]<<16)+((uint32_t)b[3]<<24);}
#endif
#ifdef FAST_TRIAL
static void baud(int fast){
    uint32_t div=HIGH_BAUD==115200?173|(10<<UART_CLKDIV_FRAG_S):520|(13<<UART_CLKDIV_FRAG_S);
    REG_WRITE(UART_CLKDIV_REG(0),fast?div:2083|(5<<UART_CLKDIV_FRAG_S));REG_SET_BIT(UART_ID_REG(0),UART_REG_UPDATE);
}
static void text_command(const char* s){while(*s)tx(*s++);}
static void port_rate(int fast){text_command(!fast?"$PCAS01,1*1D\r\n":HIGH_BAUD==115200?"$PCAS01,5*19\r\n":"$PCAS01,3*1F\r\n");}
static int port(unsigned start,unsigned end,uint32_t rate,uint32_t* word){
    for(unsigned i=start;i+18<=end;i++){const uint8_t* b=capture+i;if(b[0]!=0xba || b[1]!=0xce || le(b+2)!=0x00060008 || le(b+10)!=rate ||
            le(b+2)+le(b+6)+rate!=le(b+14) || (b[7]&0x33)!=0x33)continue;
        *word=le(b+6);return 1;}return 0;
}
#if defined(LEGACY_TRIAL) || defined(LONG_TRIAL)
// Accept the known idle 38-row receiver, including an explicit 07/00=0.
static int legacy_idle(unsigned start,unsigned end){
    unsigned seen=0,count=0;uint16_t ids[38];
    for(unsigned i=start;i+14<=end;i++){
        const uint8_t* b=capture+i;
        if(b[0]!=0xba || b[1]!=0xce || b[2]!=4 || b[3] || le(b+2)+le(b+6)!=le(b+10))continue;
        if(b[4]==5 && b[5]==1 && b[6]==6 && b[7]==1)seen|=32;
        if(b[4]==6 && b[5]==1){
            uint16_t key=(b[6]<<8)|b[7],rate=b[8]|(b[9]<<8);
            if(count==38)return 0;
            for(unsigned k=0;k<count;k++)if(ids[k]==key)return 0;
            ids[count++]=key;
#ifdef ALIAS_TRIAL
            if(key==0x0100 && !rate)seen|=64;
            // The known table omits 03/00. Stop if that differs here.
            if(key==0x0300)return 0;
#endif
            if(key==0x0700 && !rate)seen|=1;
            if(key==0x0120 && !rate)seen|=2;
            if(key==0x0310 && !rate)seen|=4;
            if(key==0x0311 && !rate)seen|=8;
            if(key==0x4e03 && rate==1)seen|=16;
        }
        i+=13;
    }
#ifdef ALIAS_TRIAL
    return count==38 && seen==127;
#else
    return count==38 && seen==63;
#endif
}
#endif
#ifdef ALIAS_TRIAL
// Count actual NAV-STATUS data at distinct receiver ticks. Rate echoes
// and CFG-MSG acknowledgements cannot establish this positive control.
static int status_stream(unsigned start,unsigned end){
    uint32_t first=0;int have=0;
    for(unsigned i=start;i+90<=end;i++){
        const uint8_t* b=capture+i;
        if(b[0]!=0xba || b[1]!=0xce || le(b+2)!=0x00010050)continue;
        uint32_t sum=0;
        for(int j=2;j<86;j+=4)sum+=le(b+j);
        if(sum!=le(b+86))continue;
        if(have && first!=le(b+6))return 1;
        have=1;first=le(b+6);i+=89;
    }
    return 0;
}
#endif
static void query(unsigned i,const uint32_t* off,unsigned n){
#if defined(LEGACY_TRIAL) || defined(LONG_TRIAL)
    static int idle;
#endif
#ifdef LONG_TRIAL
    static int between;
#endif
    static int touched,confirmed,back;static uint32_t original;uint32_t seen=0;
    switch(i){
    case 0:touched=confirmed=back=0;packet(6,0,-1);break;
    case 1:touched=port(off[0],n,9600,&original);if(touched)port_rate(1);break;
    case 2:if(touched)baud(1);break;
    case 3:if(touched)packet(6,0,-1);break;
    case 4:
        confirmed=touched && port(off[3],n,HIGH_BAUD,&seen) && seen==original;
#ifdef LONG_TRIAL
        idle=between=0;if(confirmed)packet(6,1,-1);break;
    case 5:idle=confirmed && legacy_idle(off[4],n);if(confirmed)packet(1,0x20,65535);break;
#ifdef ALIAS_TRIAL
    case 6:if(idle)packet(1,0,-1);break;
    case 7:if(idle)packet(1,0,1);break;
    case 8:case 10:case 14:case 16:case 18:if(confirmed)packet(6,1,-1);break;
    case 9:if(idle)packet(1,0,0);break;
    case 11:
        between=idle && legacy_idle(off[10],n) && status_stream(off[7],off[9]);
        if(between)packet(3,0,-1);
        break;
    case 12:if(between)packet(3,0,65535);break;
    case 13:if(between)packet(3,0,1);break;
    case 15:case 17:
        // An unlisted message could be absent from every readback.
        if(between)packet(3,0,0);
        if(idle)packet(1,0,0);
        break;
#else
    case 6:if(confirmed)text_command("$PQVERNO,R*3F\r\n");break;
    case 7:if(idle)packet(7,0,65535);break;
    case 8:if(idle)packet(7,0,1);break;
    case 9:case 11:case 14:case 16:case 18:if(confirmed)packet(6,1,-1);break;
    case 10:if(idle)packet(7,0,0);break;
    case 12:between=idle && legacy_idle(off[11],n);if(between)packet(3,0x10,65535);break;
    case 13:if(between)packet(3,0x10,1);break;
    case 15:case 17:
        if(idle && (i==15 || !legacy_idle(off[16],n))){packet(7,0,0);packet(3,0x10,0);}
        break;
#endif
    case 19:if(confirmed)packet(1,2,65535);break;
#elif defined(LEGACY_TRIAL)
        idle=0;if(confirmed)packet(6,1,-1);break;
    case 5:idle=confirmed && legacy_idle(off[4],n);if(confirmed)packet(1,0x20,65535);break;
    case 6:case 8:if(idle)packet(7,0,65535);break;
    case 7:if(idle)packet(7,0,-1);break;
    case 9:if(idle)packet(7,0,4);break;
    case 10:case 12:case 14:if(confirmed)packet(6,1,-1);break;
    case 11:if(idle)packet(7,0,0);break;
    case 13:if(idle && !legacy_idle(off[12],n))packet(7,0,0);break;
    case 15:if(confirmed)packet(1,2,65535);break;
#else
        if(confirmed)packet(1,0x20,65535);
        break;
    case 5:case 8:if(confirmed)packet(3,0x10,65535);break;
    case 6:case 9:if(confirmed)packet(3,0x11,65535);break;
    case 7:if(confirmed)packet(1,2,65535);break;
#endif
    case RESTORE_AT:if(touched)port_rate(0);break;
    case RESTORE_AT+1:if(touched)baud(0);break;
    case RESTORE_AT+2:packet(6,0,-1);break;
    case RESTORE_AT+3:back=port(off[RESTORE_AT+2],n,9600,&seen) && (!touched || seen==original);if(touched && !back)baud(1);break;
    case RESTORE_AT+4:if(touched && !back)port_rate(0);break;
    case RESTORE_AT+5:if(touched && !back)baud(0);break;
    case RESTORE_AT+6:packet(6,0,-1);break;
    }
}
#elif defined(QUIET_TRIAL)
// Demand a fresh table and its acknowledgement. Only the exact four output rates used by this experiment qualify.
static int table(unsigned start,unsigned end,int gsv){
    unsigned seen=0;for(unsigned i=start;i+14<=end;i++){const uint8_t* b=capture+i;
        if(b[0]!=0xba || b[1]!=0xce || b[2]!=4 || b[3] || le(b+2)+le(b+6)!=le(b+10))continue;
        if(b[4]==5 && b[5]==1 && b[6]==6 && b[7]==1)seen|=16;
        if(b[4]==6 && b[5]==1){int k=b[6]==0x4e && b[7]==3?0:b[6]==3 && b[7]==0x10?1:b[6]==3 && b[7]==0x11?2:b[6]==1 && b[7]==0x20?3:-1;
            if(k>=0){if(b[9] || b[8]!=(k==0?gsv:0))return 0;seen|=1u<<k;}}
        i+=13;
    }return seen==31;
}
static void restore(void){packet(1,0x20,0);packet(3,0x10,0);packet(3,0x11,0);packet(0x4e,3,1);}
static void query(unsigned i,const uint32_t* off,unsigned n){
    static int touched,quiet; // Set both from the current capture before their first use.
    switch(i){
    case 0:touched=quiet=0;packet(6,1,-1);break;
    case 1:touched=table(off[0],n,1);if(touched)packet(0x4e,3,0);break;
    case 2:case 8:case 11:case 14:case 16:packet(6,1,-1);break;
    case 3:quiet=touched && table(off[2],n,0);if(quiet)packet(1,0x20,1);break;
    case 4:if(quiet)packet(1,0x20,0);break;
    case 5:if(quiet)packet(3,0x10,65535);break;
    case 6:if(quiet)packet(3,0x11,65535);break;
    case 7:if(quiet)packet(3,0x10,1);break;
    case 9:if(quiet)packet(3,0x10,0);break;
    case 10:if(quiet)packet(3,0x11,1);break;
    case 12:if(quiet)packet(3,0x11,0);break;
    case 13:if(touched)restore();break;
    case 15:if(touched && !table(off[14],n,1))restore();break;
    case 17:packet(1,0x20,65535);break;
    }
}
#else
static void query(unsigned i,const uint32_t* off,unsigned n){
    (void)off;(void)n;
    if(!i){const char *v="$PCAS06,0*1B\r\n";while(*v)tx(*v++);return;}
    const uint8_t cl[]={0,10,6,1,3,3,3,3,1},id[]={0,4,1,0x20,0x10,0x11,0x10,0x11,0x20};
    packet(cl[i],id[i],((i>=3 && i<=5)||i==8)?65535:-1);
}
#endif
// Flush short packets as well. If the cable goes away, return to the field application.
static int usb(const uint8_t* b,unsigned n){
    while(n){unsigned wait=0;while(!(REG_READ(USB_SERIAL_JTAG_EP1_CONF_REG)&USB_SERIAL_JTAG_SERIAL_IN_EP_DATA_FREE)){
            if(++wait>3000)return 0;
            ets_delay_us(100);}
        unsigned z=n<48?n:48;for(unsigned i=0;i<z;i++)REG_WRITE(USB_SERIAL_JTAG_EP1_REG,*b++);
        REG_WRITE(USB_SERIAL_JTAG_EP1_CONF_REG,USB_SERIAL_JTAG_WR_DONE);n-=z;
    }return 1;
}
void stub_main(void){
    ets_delay_us(1);ets_set_user_start(0);
    REG_WRITE(RTC_CNTL_WDTWPROTECT_REG,0x50d83aa1);REG_WRITE(RTC_CNTL_WDTCONFIG0_REG,0);REG_WRITE(RTC_CNTL_WDTWPROTECT_REG,0);
    ets_delay_us(300000);usb((const uint8_t*)"H752BEGIN\n",10);
    uart_setup();uint32_t h[4+sizeof(when)+EXTRA]={0},n=0,i=0;
    for(unsigned ms=0;ms<END_MS;++ms){
        uint32_t err=REG_READ(UART_INT_RAW_REG(0))&(UART_RXFIFO_OVF_INT_RAW|UART_FRM_ERR_INT_RAW);
        if(err){h[1]+=!!(err&UART_RXFIFO_OVF_INT_RAW);h[2]+=!!(err&UART_FRM_ERR_INT_RAW);REG_WRITE(UART_INT_CLR_REG(0),err);}
        for(unsigned k=0;k<128 && REG_GET_FIELD(UART_STATUS_REG(0),UART_RXFIFO_CNT);k++){uint8_t b=REG_READ(UART_FIFO_REG(0));if(n<sizeof(capture))capture[n++]=b;else h[3]++;}
#ifdef LONG_TRIAL
        uint32_t* diagnostic=h+4+sizeof(when);
        if(ms>=7000 && ms<1000u*when[RESTORE_AT]){
            diagnostic[1]+=!!(err&UART_RXFIFO_OVF_INT_RAW);
            diagnostic[2]+=!!(err&UART_FRM_ERR_INT_RAW);
            diagnostic[3]=h[3];
        }
        if(ms<1000u*when[15] && n>=124*1024){
            diagnostic[0]=ms;
            while(i<15)h[4+i++]=n;
            ms=1000u*when[15]; // Stop both streams and run every restore step.
        }
#endif
        if(ms%10000==0)usb((const uint8_t*)"H752TICK\n",9);
        if(i<sizeof(when) && ms==1000u*when[i]){h[4+i]=n;if(h[4]>=128)query(i,h+4,n);++i;}
        ets_delay_us(1000);
    }
    h[0]=n;const char magic[]=MAGIC;if(usb((const uint8_t*)magic,9) && usb((uint8_t*)h,sizeof(h)) && usb(capture,n))usb((const uint8_t*)"ENDWIRE1",8);
    ets_delay_us(100000);REG_CLR_BIT(RTC_CNTL_OPTION1_REG,RTC_CNTL_FORCE_DOWNLOAD_BOOT);software_reset();
}
