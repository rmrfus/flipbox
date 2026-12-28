#include "spool_state.h"

#include <stddef.h>
#include <string.h>

#define SPOOL_STATE_MAGIC   0x42
#define SPOOL_STATE_VERSION 1

// CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, no final XOR
static uint16_t crc16_ccitt_false(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for(size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for(int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

// All multi-byte fields are little-endian
static uint16_t get_u16(const uint8_t* p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t get_u32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

void spool_state_parse(const uint8_t data[16], SpoolState* out) {
    memset(out, 0, sizeof(*out));
    if(data[0] != SPOOL_STATE_MAGIC || data[1] != SPOOL_STATE_VERSION) return;
    if(crc16_ccitt_false(data, 14) != get_u16(&data[14])) return;

    out->gross_g    = get_u16(&data[2]);
    out->tare_g     = get_u16(&data[4]);
    out->weighed_at = get_u32(&data[6]);
    out->dried_at   = get_u32(&data[10]);
    out->valid      = true;
}
