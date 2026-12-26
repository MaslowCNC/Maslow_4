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
#include <esp_task_wdt.h>
#include <algorithm>
#include <cmath>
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

    // Reads of all four belts in a second, for sizing the buffer: each is read every 2 ms or so
    // (ENCODER_READ_INTERVAL_US in Maslow.cpp)
    constexpr float  READS_PER_SECOND = 2000;
    constexpr size_t PSRAM_RESERVE    = 256 * 1024;  // left free for everything else

    static Sample*  samples     = nullptr;
    static size_t   _capacity   = 0;
    static size_t   _count      = 0;
    static uint32_t startUs     = 0;
    static uint8_t  _every      = DEFAULT_EVERY;
    static uint8_t  _skipped[4] = {};  // reads of each belt since the last one kept

    bool start(float seconds, int every, std::string& why) {
        stop();
        every         = std::clamp(every, 1, 255);
        size_t wanted = size_t(seconds * READS_PER_SECOND / every);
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
        _every = every;
        for (uint8_t& skipped : _skipped) {
            skipped = every - 1;  // so that the first read of each belt is kept
        }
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
        uint8_t& skipped = _skipped[arm & 3];
        if (++skipped < _every) {
            return;
        }
        skipped      = 0;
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
    int    every() { return _every; }

    // Writes v (mm) with three decimals using integer formatting: %f is slow enough that a full
    // buffer took longer than the task watchdog allows
    static int formatMm(char* out, size_t room, float v) {
        long um  = lroundf(v * 1000);
        long mag = um < 0 ? -um : um;
        return snprintf(out, room, "%s%ld.%03ld", um < 0 ? "-" : "", mag / 1000, mag % 1000);
    }

    bool save(const char* path, std::string& why) {
        if (!samples || _count == 0) {
            why = "nothing recorded";
            return false;
        }
        // This runs on the protocol task, which is on the 5 s task watchdog (Maslow_::update()
        // feeds it) and has an 8 KB stack: so the buffer is on the heap, internal DMA memory to
        // spare the SPI driver a bounce buffer, and the watchdog is fed after every chunk.  A save
        // without that panicked m4 twice on 2026-12-02.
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
                len += snprintf(buf + len, BUF_SIZE - len, "%u,%u,", unsigned(s.us), unsigned(s.arm));
                len += formatMm(buf + len, BUF_SIZE - len, s.target);
                buf[len++] = ',';
                len += formatMm(buf + len, BUF_SIZE - len, s.position);
                len += snprintf(buf + len, BUF_SIZE - len, ",%d,%d\n", int(s.pwm), int(s.line));
                if (len > BUF_SIZE - 100) {
                    file.write(reinterpret_cast<uint8_t*>(buf), len);
                    len = 0;
                    esp_task_wdt_reset();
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
