// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
namespace ridebook::sd {
// Use an open read-only file. Each cache miss needs one seek and one complete read.
template <class File> struct ReadStationPage {
    File &file;
    bool operator()(uint32_t page, uint8_t *dst) const {
        constexpr uint32_t block = 4096;
        const uint64_t pos = uint64_t(page) * block;
        if (!dst || pos + block > uint64_t(file.size()) || pos > UINT32_MAX)
            return false;
        return file.seek(uint32_t(pos)) && file.read(dst, block) == block;
    }
};
} // namespace ridebook::sd
