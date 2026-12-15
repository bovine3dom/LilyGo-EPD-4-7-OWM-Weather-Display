// SPDX-License-Identifier: GPL-3.0-only
// ESP-IDF REG_SET_BITS takes (register, value, mask). Save just the two
// pull bits. Other controller bits can change while the CPU sleeps.
constexpr uint32_t usbPullMask=USB_SERIAL_JTAG_PAD_PULL_OVERRIDE|USB_SERIAL_JTAG_DP_PULLUP;
uint32_t detachUsbData(){
    // HWCDC::flush waits indefinitely on a host that has stopped reading.
    delay(25);
    uint32_t pull=REG_READ(USB_SERIAL_JTAG_CONF0_REG)&usbPullMask;
    REG_SET_BITS(USB_SERIAL_JTAG_CONF0_REG,USB_SERIAL_JTAG_PAD_PULL_OVERRIDE,usbPullMask);
    delay(25);
    return pull;
}
void restoreUsbData(uint32_t pull){
    // Enumeration takes time. Leave the receiver free to drain until a
    // power poll sees TX space or the host requests a reply.
    Serial.setTxTimeoutMs(0);
    REG_SET_BITS(USB_SERIAL_JTAG_CONF0_REG,pull,usbPullMask);
}
