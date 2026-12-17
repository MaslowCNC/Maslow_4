// Copyright (c) 2026 Maslow CNC. All rights reserved.
// Use of this source code is governed by a GPLv3 license that can be found in the LICENSE file with
// following exception: it may not be used for any reason by MakerMade or anyone with a business or personal connection to MakerMade

#pragma once

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace Spindles {
    // The fault code from a spindle board status line,
    // "T:<STATE>,P:<deg>,R:<rpm>,F:<code>,L:<bits>,Z:<tool state>" (the ESP32 and G474 spindle
    // firmware both send it; older builds leave out ",L:" and ",Z:", and the G474 one ",Z:").
    // Returns false, leaving `fault` alone, unless the line has exactly that shape: the fields in
    // that order and no others, an upper-case state, and digits only in F, L and Z.
    //
    // Bytes get lost on the link (the XY board drops a chunk each time a flash write stalls it
    // while it saves a trip recording), and what is left of a clipped status line runs into a
    // later line.  A strstr("F:") then read the code from whatever followed, often 0: on
    // 2026-12-11 that made a fault the spindle board had held all along look like a new one,
    // twice, and the XY board stopped and re-homed an idle machine.
    inline bool statusLineFault(const char* line, uint8_t& fault) {
        static const char* const tags[] = { "T:", "P:", "R:", "F:", "L:", "Z:" };
        const char*              code   = nullptr;
        int                      fields = 0;
        const char*              p      = line;
        for (;;) {
            if (fields == 6 || strncmp(p, tags[fields], 2) != 0) {
                return false;
            }
            p += 2;
            const char* value = p;
            while (*p && *p != ',') {
                ++p;
            }
            if (p == value) {
                return false;
            }
            for (const char* q = value; q < p; ++q) {
                bool ok = fields == 0 ? isupper((unsigned char)*q) : fields >= 3 ? isdigit((unsigned char)*q) : true;
                if (!ok) {
                    return false;
                }
            }
            if (fields == 3) {
                code = value;
            }
            ++fields;
            if (*p == '\0') {
                break;
            }
            ++p;  // the ','
        }
        if (fields < 4) {
            return false;
        }
        long v = strtol(code, nullptr, 10);
        if (v > 255) {
            return false;
        }
        fault = (uint8_t)v;
        return true;
    }
}
