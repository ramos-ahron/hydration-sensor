#include "ble/packet.h"

#include <errno.h>
#include <string.h>

#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/util.h>

#define PACKET_CRC_OFF (PACKET_SIZE - PACKET_WIRE_SIZE_u16)

#define PUT_u8(p, v)  (*(p) = (v))
#define PUT_u16(p, v) sys_put_le16((v), (p))
#define PUT_i16(p, v) sys_put_le16((uint16_t)(v), (p))
#define PUT_u32(p, v) sys_put_le32((v), (p))

#define GET_u8(p)  (*(p))
#define GET_u16(p) sys_get_le16(p)
#define GET_i16(p) ((int16_t)sys_get_le16(p))
#define GET_u32(p) sys_get_le32(p)

#define SERIALIZE_FIELD(name, type, scale, unit)                                                   \
    PUT_##type(p, pkt->name);                                                                      \
    p += PACKET_WIRE_SIZE_##type;

#define PARSE_FIELD(name, type, scale, unit)                                                       \
    pkt->name = GET_##type(p);                                                                     \
    p += PACKET_WIRE_SIZE_##type;

BUILD_ASSERT(PACKET_SIZE == 18, "BLE packet version 3 is 18 bytes");

void packet_init(struct packet *pkt, uint16_t session_id, uint32_t timestamp_s, uint16_t sequence)
{
    memset(pkt, 0, sizeof(*pkt));
    pkt->version = PACKET_VERSION;
    pkt->session_id = session_id;
    pkt->timestamp_s = timestamp_s;
    pkt->sequence = sequence;
}

size_t packet_serialize(const struct packet *pkt, uint8_t out[PACKET_SIZE])
{
    uint8_t *p = out;

    PACKET_FIELDS(SERIALIZE_FIELD)

    sys_put_le16(crc16_itu_t(PACKET_CRC_INIT, out, PACKET_CRC_OFF), &out[PACKET_CRC_OFF]);
    return PACKET_SIZE;
}

int packet_parse(const uint8_t *buf, size_t len, struct packet *pkt)
{
    const uint8_t *p = buf;

    if (len != PACKET_SIZE) {
        return -EMSGSIZE;
    }
    if (crc16_itu_t(PACKET_CRC_INIT, buf, PACKET_CRC_OFF) != sys_get_le16(&buf[PACKET_CRC_OFF])) {
        return -EBADMSG;
    }

    PACKET_FIELDS(PARSE_FIELD)
    return 0;
}

int packet_frag_count(size_t pkt_len, size_t att_payload, size_t *count)
{
    if (pkt_len == 0 || att_payload <= PACKET_FRAG_HDR_LEN) {
        return -EMSGSIZE;
    }

    const size_t chunk = att_payload - PACKET_FRAG_HDR_LEN;
    const size_t n = (pkt_len - 1) / chunk + 1;

    if (n > UINT8_MAX) {
        return -EMSGSIZE;
    }
    *count = n;
    return 0;
}

int packet_frag_build(const uint8_t *pkt, size_t pkt_len, uint16_t session_id, uint16_t sequence,
                      uint8_t index, size_t att_payload, uint8_t *out, size_t *out_len)
{
    size_t count;
    const int err = packet_frag_count(pkt_len, att_payload, &count);

    if (err) {
        return err;
    }
    if (index >= count) {
        return -EINVAL;
    }

    const size_t chunk = att_payload - PACKET_FRAG_HDR_LEN;
    const size_t off = (size_t)index * chunk;
    const size_t n = MIN(chunk, pkt_len - off);

    sys_put_le16(session_id, &out[0]);
    sys_put_le16(sequence, &out[2]);
    out[4] = index;
    out[5] = (uint8_t)count;
    memcpy(&out[PACKET_FRAG_HDR_LEN], &pkt[off], n);
    *out_len = PACKET_FRAG_HDR_LEN + n;
    return 0;
}
