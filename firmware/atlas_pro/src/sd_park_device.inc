// SPDX-License-Identifier: GPL-3.0-only
// One timed comparison after the normal final log sync. Both readers and
// the recorder release SPI before this fixture runs on the application task.
namespace sdPark {
enum Mode {Normal, Powered, PoweredHigh, PoweredLow, Clocks, Status, Idle, Settle, Low, PoweredIdle};
constexpr int CS=12,Clock=14,Out=13,In=21,RadioCS=46;
void output(int pin,int level){digitalWrite(pin,level);pinMode(pin,OUTPUT);}
void highBus(){
    output(CS,HIGH);output(RadioCS,HIGH);
    output(Clock,LOW);output(Out,HIGH);
}
int r1=-1,r2=-1,reset=-1;
int response(uint8_t command,uint8_t crc){
    SPI.transfer(command);
    for(int i=0;i<4;++i)SPI.transfer(0);
    SPI.transfer(crc);
    for(int i=0;i<10;++i){int r=SPI.transfer(0xff);if(!(r&128))return r;}
    return -1;
}
bool tail(unsigned mode){
    // Fixed SD packets only. The six command bytes include CRC7 and the end bit.
    output(CS,HIGH);output(RadioCS,HIGH);
    SPI.begin(Clock,In,Out);SPI.beginTransaction(SPISettings(400000,MSBFIRST,SPI_MODE0));
    SPI.transfer(0xff);digitalWrite(CS,LOW);
    bool ok=true;
    for(int i=0;i<10;++i)if(SPI.transfer(0xff)!=0xff)ok=false;
    if(ok && mode!=Clocks){
        r1=response(0x4d,0x0d);r2=SPI.transfer(0xff); // CMD13: SEND_STATUS
        ok=r1==0 && r2==0;
        if(ok && (mode==Idle || mode==PoweredIdle)){
            digitalWrite(CS,HIGH);SPI.transfer(0xff);digitalWrite(CS,LOW);
            if(SPI.transfer(0xff)==0xff)reset=response(0x40,0x95); // CMD0: GO_IDLE_STATE
            ok=reset==1;
        }
    }
    digitalWrite(CS,HIGH);
    for(int i=0;i<16;++i)SPI.transfer(0xff);
    SPI.endTransaction();SPI.end();
    return ok;
}
bool prepare(unsigned mode,bool safe){
    r1=r2=reset=-1;
    if(!safe || mode<Powered || mode>PoweredIdle)return false;
    if(mode==Clocks || mode==Status || mode==Idle || mode==PoweredIdle)return tail(mode);
    if(mode==Settle){
        highBus();delay(2000);
        pinMode(Out,INPUT);pinMode(Clock,INPUT);
    }
    return true;
}
bool keepPower(unsigned mode){return mode==Powered || mode==PoweredHigh || mode==PoweredLow || mode==PoweredIdle;}
void pins(unsigned mode){
    // Only the card has a permanent supply. Drive MOSI high exclusively
    // while the shared radio supply is on. MISO stays an input throughout.
    if(keepPower(mode)){
        output(CS,HIGH);output(RadioCS,HIGH);
        if(mode==PoweredHigh)highBus();
        if(mode==PoweredLow){output(Clock,LOW);output(Out,LOW);}
    }else if(mode==Low){output(CS,HIGH);output(Clock,LOW);output(Out,LOW);}
}
void report(unsigned mode){
    int levels=(digitalRead(CS)<<3)|(digitalRead(Clock)<<2)|(digitalRead(Out)<<1)|digitalRead(In);
    int gps=digitalRead(44);
    pinMode(Out,INPUT);pinMode(Clock,INPUT);
    Serial.printf("SDPARK step=%u pins=%x rx=%d r1=%d r2=%d reset=%d\n",mode,unsigned(levels),gps,r1,r2,reset);
}
}
