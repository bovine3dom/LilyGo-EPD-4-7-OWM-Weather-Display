// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <atomic>
#ifdef ARDUINO_ARCH_ESP32
#include <Arduino.h>
#endif

namespace badge::card {
// The caller owns this batch on its internal stack until the worker
// joins. Each clock owns its inputs, cache and result slot. Leave
// reduction, storage and all UI updates on the application task.
struct ClockBatch {
    void* args;
    void (*step)(void*,unsigned);
    unsigned count;
    std::atomic<unsigned> next{0};
    void run(){
        for(;;){
            unsigned i=next.fetch_add(1,std::memory_order_relaxed);
            if(i>=count)return;
            step(args,i);
        }
    }
    using Dispatch=void(*)(ClockBatch&);
    template<class Step>
    static void apply(Dispatch dispatch,unsigned n,Step step){
        if(!dispatch || n<2){
            for(unsigned i=0;i<n;++i)step(i);
            return;
        }
        ClockBatch batch{&step,[](void* task,unsigned i){(*static_cast<Step*>(task))(i);},n};
        dispatch(batch);
    }
};
#ifdef ARDUINO_ARCH_ESP32
// There is one application task for both saved replay and live journeys.
// Keep the opposite core available to the panel, map and radio tasks.
class ClockWorker {
    TaskHandle_t task=nullptr;
    SemaphoreHandle_t done=nullptr;
    ClockBatch* work=nullptr;
    static constexpr unsigned Stack=12288;
    void loop(){
        for(;;){
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            work->run();
            xSemaphoreGive(done);
        }
    }
    bool ready(){
        if(xPortGetCoreID()!=1)return false;
        if(!task){
            constexpr unsigned ram=MALLOC_CAP_8BIT|MALLOC_CAP_INTERNAL;
            if(heap_caps_get_free_size(ram)<Stack+56*1024)return false;
            if(!done)done=xSemaphoreCreateBinary();
            if(done && xTaskCreatePinnedToCore([](void* p){static_cast<ClockWorker*>(p)->loop();},
                    "rail_clocks",Stack,this,1,&task,0)!=pdPASS)task=nullptr;
        }
        return task;
    }
    void share(ClockBatch& b){
        if(!ready()){b.run();return;}
        work=&b;xTaskNotifyGive(task);
        b.run();
        xSemaphoreTake(done,portMAX_DELAY);
        work=nullptr;
    }
    static ClockWorker& instance(){static ClockWorker worker;return worker;}
public:
    static void dispatch(ClockBatch& b){instance().share(b);}
    static unsigned headroom(){
        auto t=instance().task;return t?uxTaskGetStackHighWaterMark(t):0;
    }
};
#endif
}
