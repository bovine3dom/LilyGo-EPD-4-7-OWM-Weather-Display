// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <nvs.h>
#include <cstddef>
#include <cstdint>
namespace ridebook::sd {
// Use an open handle for this ride's own NVS namespace. The caller owns opening and closing it.
struct StationNvs {
    nvs_handle_t handle;
    static const char *key(unsigned i) { return i ? "obs1" : "obs0"; }
    int read(unsigned i, uint8_t *dst, size_t cap) {
        size_t n = 0;
        auto status = nvs_get_blob(handle, key(i), nullptr, &n);
        if (status == ESP_ERR_NVS_NOT_FOUND)
            return 0;
        if (status != ESP_OK)
            return -1;
        if (!n || n > cap)
            return int(cap + 1);
        status = nvs_get_blob(handle, key(i), dst, &n);
        return status == ESP_OK ? int(n) : -1;
    }
    bool write(unsigned i, const uint8_t *src, size_t n) {
        return nvs_set_blob(handle, key(i), src, n) == ESP_OK && nvs_commit(handle) == ESP_OK;
    }
};
} // namespace ridebook::sd
