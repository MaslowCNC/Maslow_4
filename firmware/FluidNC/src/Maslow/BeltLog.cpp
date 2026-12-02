// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#include "BeltLog.h"

#include "../FileStream.h"
#include "../FluidPath.h"  // SD
#include "../Logging.h"
#include "../Planner.h"  // plan_get_current_block()
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <cstdio>

namespace BeltLog {
    struct Sample {
        uint32_t us;        // since the first sample
        float    target;    // mm
        float    position;  // mm
        int32_t  line;      // G-code file line of the running planner block, 0 if none
        int16_t  pwm;       // PID output before the floor mapping, -1023..1023
        uint8_t  arm;       // 0..3: TL, TR, BL, BR
    };

    // Each belt is read ~250 times a second
    constexpr float  SAMPLES_PER_SECOND = 1000;
    constexpr size_t PSRAM_RESERVE      = 256 * 1024;  // left free for everything else

    static Sample*  samples   = nullptr;
    static size_t   _capacity = 0;
    static size_t   _count    = 0;
    static uint32_t startUs   = 0;

    bool start(float seconds, std::string& why) {
        stop();
        size_t wanted = size_t(seconds * SAMPLES_PER_SECOND);
        size_t free   = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
        size_t room   = free > PSRAM_RESERVE ? (free - PSRAM_RESERVE) / sizeof(Sample) : 0;
        if (wanted == 0 || room == 0) {
            why = "no room: " + std::to_string(free / 1024) + " KB of PSRAM free";
            return false;
        }
        _capacity = std::min(wanted, room);
        samples   = static_cast<Sample*>(heap_caps_malloc(_capacity * sizeof(Sample), MALLOC_CAP_SPIRAM));
        if (!samples) {
            _capacity = 0;
            why       = "allocation failed";
            return false;
        }
        _count = 0;
        return true;
    }

    void stop() {
        heap_caps_free(samples);
        samples   = nullptr;
        _capacity = 0;
        _count    = 0;
    }

    bool recording() { return samples && _count < _capacity; }

    void record(int arm, double target, double position, double pwm) {
        if (!recording()) {
            return;
        }
        uint32_t now = micros();
        if (_count == 0) {
            startUs = now;
        }
        plan_block_t* block = plan_get_current_block();
        samples[_count++]   = { now - startUs, float(target), float(position), block ? block->file_line_number : 0, int16_t(pwm), uint8_t(arm) };
        if (_count == _capacity) {
            log_info("Belt log full: " << _count << " samples");
        }
    }

    size_t count() { return _count; }
    size_t capacity() { return _capacity; }

    bool save(const char* path, std::string& why) {
        if (!samples || _count == 0) {
            why = "nothing recorded";
            return false;
        }
        // This runs on the protocol task, whose 8 KB stack the SD driver also needs: a 4 KB buffer
        // there overflowed it (panic in the SPI driver, 2026-12-02).  Internal DMA memory also
        // spares the SPI driver a bounce buffer.
        constexpr size_t BUF_SIZE = 4096;
        char*            buf      = static_cast<char*>(heap_caps_malloc(BUF_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
        if (!buf) {
            why = "no memory for the write buffer";
            return false;
        }
        bool ok = true;
        try {
            FileStream file(path, "w", SD);
            size_t     len = snprintf(buf, BUF_SIZE, "us,arm,target,position,pwm,line\n");
            for (size_t i = 0; i < _count; i++) {
                const Sample& s = samples[i];
                len += snprintf(buf + len,
                                BUF_SIZE - len,
                                "%u,%u,%.3f,%.3f,%d,%d\n",
                                unsigned(s.us),
                                unsigned(s.arm),
                                s.target,
                                s.position,
                                int(s.pwm),
                                int(s.line));
                if (len > BUF_SIZE - 100) {
                    file.write(reinterpret_cast<uint8_t*>(buf), len);
                    len = 0;
                }
            }
            file.write(reinterpret_cast<uint8_t*>(buf), len);
        } catch (...) {
            why = "can't write " + std::string(path);
            ok  = false;
        }
        heap_caps_free(buf);
        return ok;
    }
}
