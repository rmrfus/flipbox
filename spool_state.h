#pragma once

#include <stdbool.h>
#include <stdint.h>

// Spool state a spool scale keeps in block 8 (sector 2); this reader follows
// format version 1
#define SPOOL_STATE_BLOCK     8
#define SPOOL_STATE_NO_WEIGHT 0xFFFF // gross_g / tare_g unknown

typedef struct {
    bool     valid;      // magic, version and CRC matched
    uint16_t gross_g;    // SPOOL_STATE_NO_WEIGHT = unknown
    uint16_t tare_g;     // SPOOL_STATE_NO_WEIGHT = unknown
    uint32_t weighed_at; // Unix time (UTC), 0 = unknown
    uint32_t dried_at;   // Unix time (UTC), 0 = unknown
} SpoolState;

// A block that fails the magic, the version or the CRC (all zeros on a fresh
// tag, a torn write, a later version) leaves valid false: "no state"
void spool_state_parse(const uint8_t data[16], SpoolState* out);
