// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace badge::drive {
// The application gives the card to the USB task until restart.
bool open(bool writable);
bool start();
bool ejected();
[[noreturn]] void finish();
}
