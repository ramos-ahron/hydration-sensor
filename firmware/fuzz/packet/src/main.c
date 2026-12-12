#include "ble/packet.h"

#include <errno.h>
#include <nsi_cpu_if.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/util.h>

#define FUZZ_CRC_OFF      (PACKET_SIZE - PACKET_WIRE_SIZE_u16)
#define FUZZ_MAX_PAYLOAD  4096
#define FUZZ_MAX_FRAGMENT (UINT8_MAX + 1)
#define FUZZ_SESSION_ID   0x0708
#define FUZZ_SEQUENCE     0x0D0E

NATIVE_SIMULATOR_IF int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static void require(bool holds)
{
    if (!holds) {
        __builtin_trap();
    }
}

static void check_parse(const uint8_t *data, size_t size)
{
    struct packet pkt;
    uint8_t out[PACKET_SIZE];
    const int err = packet_parse(data, size, &pkt);

    if (err != 0) {
        require(err == (size == PACKET_SIZE ? -EBADMSG : -EMSGSIZE));
        return;
    }
    require(packet_serialize(&pkt, out) == PACKET_SIZE);
    require(memcmp(out, data, PACKET_SIZE) == 0);
}

static void check_sealed(const uint8_t *data, size_t size)
{
    uint8_t sealed[PACKET_SIZE] = { 0 };
    struct packet pkt;

    memcpy(sealed, data, MIN(size, (size_t)FUZZ_CRC_OFF));
    sys_put_le16(crc16_itu_t(PACKET_CRC_INIT, sealed, FUZZ_CRC_OFF), &sealed[FUZZ_CRC_OFF]);
    require(packet_parse(sealed, sizeof(sealed), &pkt) == 0);
    check_parse(sealed, sizeof(sealed));
}

static void check_fragments(const uint8_t *data, size_t size)
{
    static uint8_t joined[FUZZ_MAX_PAYLOAD];
    uint8_t frag[FUZZ_MAX_FRAGMENT];
    size_t count;
    size_t frag_len;
    size_t joined_len = 0;

    if (size < 1 || size - 1 > sizeof(joined)) {
        return;
    }

    const size_t att_payload = data[0];
    const uint8_t *payload = &data[1];
    const size_t len = size - 1;

    if (packet_frag_count(len, att_payload, &count) != 0) {
        return;
    }
    for (size_t i = 0; i < count; i++) {
        require(packet_frag_build(payload, len, FUZZ_SESSION_ID, FUZZ_SEQUENCE, (uint8_t)i,
                                  att_payload, frag, &frag_len)
                == 0);
        require(frag_len > PACKET_FRAG_HDR_LEN && frag_len <= att_payload);
        require(sys_get_le16(&frag[0]) == FUZZ_SESSION_ID);
        require(sys_get_le16(&frag[2]) == FUZZ_SEQUENCE);
        require(frag[4] == i && frag[5] == count);
        require(joined_len + frag_len - PACKET_FRAG_HDR_LEN <= len);
        memcpy(&joined[joined_len], &frag[PACKET_FRAG_HDR_LEN], frag_len - PACKET_FRAG_HDR_LEN);
        joined_len += frag_len - PACKET_FRAG_HDR_LEN;
    }
    require(joined_len == len);
    require(memcmp(joined, payload, len) == 0);
    require(packet_frag_build(payload, len, FUZZ_SESSION_ID, FUZZ_SEQUENCE, (uint8_t)count,
                              att_payload, frag, &frag_len)
            == -EINVAL);
}

int main(void)
{
    return 0;
}

NATIVE_SIMULATOR_IF int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    check_parse(data, size);
    check_sealed(data, size);
    check_fragments(data, size);
    return 0;
}
