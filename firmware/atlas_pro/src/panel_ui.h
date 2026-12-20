// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <atomic>
#include <new>
#include <EPD_Painter_1bit.h>
#include "h752_ui.h"
#include "page_feedback.h"

namespace badge {
class PanelUI {
    using Pulse=PageFeedback<EPD_Painter1bit>;
    EPD_Painter1bit& glass;PanelTouch& sensor;Pulse* pulse=nullptr;TaskHandle_t task=nullptr;
    SemaphoreHandle_t mutex=nullptr;bool parked=false,touchOn=true;uint32_t buttonTick=0;
    struct Guard {SemaphoreHandle_t m;explicit Guard(SemaphoreHandle_t s):m(s){xSemaphoreTake(m,portMAX_DELAY);}~Guard(){xSemaphoreGive(m);}};
    void run(){for(;;){bool asleep;unsigned pollMs=24;
        {Guard g(mutex);asleep=parked;if(!asleep){
            // Use the shared HAL bus lock and private RX buffers. Wire's RX cursor belongs to the application.
            if(touchOn){Contacts c{};auto e=sensor.poll(c);pulse->touch(e,c,millis());}
            auto now=millis();pulse->tick(now);
            if(pulse->keyboard())pollMs=10;
            if(now-buttonTick>=35){buttonTick=now;uint8_t reg=1,bits=0;size_t got=0;
                bool ok=i2cWriteReadNonStop(0,0x20,&reg,1,&bits,1,40,&got)==ESP_OK && got==1;
                panelGood=ok?int(bool(bits&0x40)):-1;if(ok)pulse->button(!(bits&4),millis());}
        }}
        ulTaskNotifyTake(pdTRUE,asleep?portMAX_DELAY:pdMS_TO_TICKS(pollMs));
    }}
public:
    std::atomic<int> panelGood{-1};
    PanelUI(EPD_Painter1bit& s,PanelTouch& t):glass(s),sensor(t){}
    bool begin(){
        auto clean=(uint8_t*)ps_malloc(Pulse::Bytes),scratch=(uint8_t*)ps_malloc(Pulse::Bytes);mutex=xSemaphoreCreateMutex();
        if(clean && scratch && mutex)pulse=new(std::nothrow) Pulse(glass,clean,scratch);
        if(pulse && xTaskCreatePinnedToCore([](void* p){static_cast<PanelUI*>(p)->run();},"atlas_input",4096,this,4,&task,xPortGetCoreID())==pdPASS)return true;
        delete pulse;pulse=nullptr;free(clean);free(scratch);if(mutex)vSemaphoreDelete(mutex);return false;
    }
    void load(bool user){Guard g(mutex);if(!parked)pulse->load(millis(),user);}
    UiTiming timing(){Guard g(mutex);return pulse->timing();}
    bool occupied(){Guard g(mutex);return pulse->occupied();}
    bool settled(uint8_t* dst,View view){Guard g(mutex);return !parked && pulse->settled(dst,view);}
    bool waiting(){Guard g(mutex);return pulse->waiting();}
    UiAction take(){Guard g(mutex);return pulse->take(millis());}
    UiAction takeEdits(){Guard g(mutex);return pulse->takeEdits();}
    bool leavingSearch(){Guard g(mutex);return pulse->leavingSearch();}
    bool motion(Contacts& c){Guard g(mutex);return pulse->motion(c);}
    void touchEnabled(bool on){Guard g(mutex);touchOn=on;if(!on)pulse->touch(TouchReport::Cancel,{},millis());}
    void panelOff(bool off){Guard g(mutex);pulse->mute(off);}
    void park(){Guard g(mutex);parked=true;pulse->reset();}
    // Keep the accepted page and hit targets during an automatic nap. Finish every ink transition first.
    bool tryNap(){Guard g(mutex);if(parked || !pulse->maintenanceOK() || !glass.isIdle())return false;parked=true;return true;}
    void resumeNap(){Guard g(mutex);parked=false;xTaskNotifyGive(task);}
    void wake(const uint8_t* terminal){Guard g(mutex);pulse->seed(terminal);parked=false;xTaskNotifyGive(task);}
    // Pay a deferred maintenance clear even if the destination stays completely still.
    bool clearIdle(){
        {Guard g(mutex);if(parked || !pulse->maintenanceOK() || !glass.isIdle())return false;pulse->beginClear();}
        glass.clear();{Guard g(mutex);pulse->endClear();}return true;
    }
    struct Result {bool painted,cleared;};
    Result publish(const uint8_t* f,const HitPage& p,bool clear,bool settle){
        {Guard g(mutex);clear&=pulse->maintenanceOK();if(clear)pulse->beginClear();}
        if(clear)glass.clear(); // Complete the physical waveform; input can still queue a flash during it.
        bool used;
        {Guard g(mutex);used=pulse->publish(f,p,millis());if(clear)pulse->endClear();}
        if(settle || clear)while(!glass.isIdle())delay(2);
        return {used,clear};
    }
};
}
