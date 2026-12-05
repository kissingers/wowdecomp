#include "WGUID.h"
#if defined(WOWDECOMP_ARCH_64)
#include <cstring>
#include <intrin.h>
#endif
#include "Engine/Source/Base/CDataStore.h"

// VERIFY: df1d6b6b auto
// OFFSET: 0x0076DC20
CDataStore& operator>>(CDataStore& msg, SmartGUID& guid) {
    guid.m_guid = 0;

    uint8_t mask = 0;
    msg.Get(mask);

#if defined(WOWDECOMP_ARCH_64)
    if (!mask) {
        return msg;
    }

    uint32_t count = __popcnt(mask);
    if (!msg.FetchRead(msg.m_read, count)) {
        return msg;
    }

    const uint8_t* src = &msg.m_data[msg.m_read - msg.m_base];
    msg.m_read += count;

    uint32_t m = mask;
    uint64_t g = 0;
    for (uint32_t j = 0; j < count; j++) {
        unsigned long bit = 0;
        _BitScanForward(&bit, m);
        m &= m - 1;
        g |= static_cast<uint64_t>(src[j]) << (bit << 3);
    }
    guid.m_guid = g;
#else
    for (uint32_t i = 0, bit = 0; i < 64; i += 8, bit++) {
        if (mask & (1 << bit)) {
            uint8_t byte;
            msg.Get(byte);
            guid.m_guid |= static_cast<uint64_t>(byte) << i;
        }
    }
#endif

    return msg;
}

// VERIFY: 1f3fd382 auto
// OFFSET: 0x0076DC80
CDataStore& SmartGUID::Put(CDataStore& msg) const {
#if defined(WOWDECOMP_ARCH_64)
    uint8_t buf[9];
    uint8_t mask = 0;
    uint32_t len = 1;
    uint64_t g = this->m_guid;

    for (uint32_t bit = 0; g; bit++, g >>= 8) {
        uint8_t byte = static_cast<uint8_t>(g);
        if (byte) {
            mask |= static_cast<uint8_t>(1u << bit);
            buf[len++] = byte;
        }
    }

    buf[0] = mask;
    return msg.PutArray(buf, len);
#else
    uint8_t mask = 0;
    uint32_t maskPos = msg.m_size;
    msg.Put(static_cast<uint8_t>(0));

    for (uint32_t i = 0, bit = 0; i < 64; i += 8, bit++) {
        uint8_t byte = static_cast<uint8_t>(this->m_guid >> i);

        if (byte) {
            mask |= 1 << bit;
            msg.Put(byte);
        }
    }

    return msg.Set(maskPos, mask);
#endif
}

// VERIFY: e2576b60 auto
// OFFSET: 0x0076DD00
CDataStore& operator<<(CDataStore& msg, const SmartGUID& guid) {
    guid.Put(msg);
    return msg;
}
