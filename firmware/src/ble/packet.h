#ifndef PACKET_H
#define PACKET_H

#include <stddef.h>
#include <stdint.h>

#define PACKET_VERSION 3

#define PACKET_FRAG_HDR_LEN 6

#define PACKET_FIELDS(X)                                                                           \
    X(version, u8, 1, "")                                                                          \
    X(session_id, u16, 1, "")                                                                      \
    X(timestamp_s, u32, 1, "s")                                                                    \
    X(sequence, u16, 1, "")                                                                        \
    X(temp_centi_c, i16, 0.01, "C")                                                                \
    X(a_rms_mm_s2, i16, 0.001, "m/s^2")                                                            \
    X(battery_mv, i16, 1, "mV")                                                                    \
    X(reject, u8, 1, "")                                                                           \
    X(record_crc16, u16, 1, "")

#define PACKET_WIRE_SIZE_u8  1
#define PACKET_WIRE_SIZE_u16 2
#define PACKET_WIRE_SIZE_i16 2
#define PACKET_WIRE_SIZE_u32 4
#define PACKET_CTYPE_u8      uint8_t
#define PACKET_CTYPE_u16     uint16_t
#define PACKET_CTYPE_i16     int16_t
#define PACKET_CTYPE_u32     uint32_t

#define PACKET_FIELD_SIZE(name, type, scale, unit)   +PACKET_WIRE_SIZE_##type
#define PACKET_FIELD_MEMBER(name, type, scale, unit) PACKET_CTYPE_##type name;

#define PACKET_SIZE     (0 PACKET_FIELDS(PACKET_FIELD_SIZE))
#define PACKET_CRC_INIT 0xFFFFu

struct packet {
    PACKET_FIELDS(PACKET_FIELD_MEMBER)
};

void packet_init(struct packet *pkt, uint16_t session_id, uint32_t timestamp_s, uint16_t sequence);

size_t packet_serialize(const struct packet *pkt, uint8_t out[PACKET_SIZE]);

int packet_parse(const uint8_t *buf, size_t len, struct packet *pkt);

int packet_frag_count(size_t pkt_len, size_t att_payload, size_t *count);

int packet_frag_build(const uint8_t *pkt, size_t pkt_len, uint16_t session_id, uint16_t sequence,
                      uint8_t index, size_t att_payload, uint8_t *out, size_t *out_len);

#endif
