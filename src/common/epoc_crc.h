#ifndef AC_EPOC_CRC_H
#define AC_EPOC_CRC_H

#include "ac.h"

static inline u16 epoc_crc16(const u8 *p, size_t count, size_t stride)
{
    u16 crc = 0;
    for (; count; count--, p += stride) {
        int bit;
        crc ^= (u16)*p << 8;
        for (bit = 0; bit < 8; bit++)
            crc = (u16)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    }
    return crc;
}

static inline u32 epoc_uid_crc(const u8 *uids)
{
    return epoc_crc16(uids, 6, 2) | ((u32)epoc_crc16(uids+1, 6, 2) << 16);
}

#endif
