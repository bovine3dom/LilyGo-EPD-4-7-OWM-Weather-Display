// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <Arduino.h>
namespace badge {
// Release lines to the unpowered radio. Select both devices high before the shared supply comes up.
struct RadioPins {
    static constexpr int SdCs=12,LoraCs=46;
    static void deselect(){pinMode(SdCs,OUTPUT);digitalWrite(SdCs,HIGH);pinMode(LoraCs,OUTPUT);digitalWrite(LoraCs,HIGH);}
    static void releasePins(){for(int p:{14,21,13,1,10,47,LoraCs})pinMode(p,INPUT);pinMode(SdCs,INPUT_PULLUP);}
};
}
