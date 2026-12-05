#include "ble/packet.h"

#include <errno.h>
#include <string.h>

#include <zephyr/sys/byteorder.h>
#include <zephyr/ztest.h>

#define FRAG_BUF_LEN 244

ZTEST_SUITE(packet, NULL, NULL, NULL, NULL, NULL);

static void mk_pkt(struct packet *pkt)
{
    packet_init(pkt, 0x0506, 0x090A0B0C, 0x0708);
    pkt->temp_centi_c = -1234;
    pkt->a_rms_mm_s2 = INT16_MIN;
    pkt->battery_mv = 3000;
}

static size_t reassemble(const uint8_t *pkt, size_t len, size_t att, uint8_t *out)
{
    uint8_t f[FRAG_BUF_LEN];
    size_t n, total = 0;

    zassert_ok(packet_frag_count(len, att, &n), "count of %zu bytes at ATT %zu failed", len, att);
    for (size_t i = 0; i < n; i++) {
        size_t w;

        zassert_ok(packet_frag_build(pkt, len, 0xBEEF, 0x1234, i, att, f, &w),
                   "fragment %zu of %zu at ATT %zu failed", i, n, att);
        zassert_equal(sys_get_le16(&f[0]), 0xBEEF, "fragment %zu: session 0x%04x, want 0xBEEF", i,
                      sys_get_le16(&f[0]));
        zassert_equal(sys_get_le16(&f[2]), 0x1234, "fragment %zu: sequence 0x%04x, want 0x1234", i,
                      sys_get_le16(&f[2]));
        zassert_equal(f[4], i, "fragment %zu: index %u, want %zu", i, f[4], i);
        zassert_equal(f[5], n, "fragment %zu: count %u, want %zu", i, f[5], n);
        zassert_true(w <= att, "fragment %zu is %zu bytes, over ATT %zu", i, w, att);
        if (i + 1 < n) {
            zassert_equal(w, att, "fragment %zu of %zu is %zu bytes, want a full %zu", i, n, w,
                          att);
        }
        memcpy(&out[total], &f[PACKET_FRAG_HDR_LEN], w - PACKET_FRAG_HDR_LEN);
        total += w - PACKET_FRAG_HDR_LEN;
    }
    return total;
}

static void assert_frag_len(const uint8_t *pkt, uint8_t index, size_t att, size_t want)
{
    uint8_t f[FRAG_BUF_LEN];
    size_t w;
    const int err = packet_frag_build(pkt, PACKET_SIZE, 1, 2, index, att, f, &w);

    zassert_ok(err, "fragment %u at ATT %zu returned %d", index, att, err);
    zassert_equal(w, want, "fragment %u at ATT %zu is %zu bytes, want %zu", index, att, w, want);
}

ZTEST(packet, test_init)
{
    struct packet a;

    memset(&a, 0xA5, sizeof(a));
    packet_init(&a, 0x0506, 0x090A0B0C, 0x0708);
    zassert_equal(a.version, PACKET_VERSION, "version %u, want %d", a.version, PACKET_VERSION);
    zassert_equal(a.session_id, 0x0506, "session 0x%04x, want 0x0506", a.session_id);
    zassert_equal(a.timestamp_s, 0x090A0B0C, "timestamp 0x%08x, want 0x090A0B0C", a.timestamp_s);
    zassert_equal(a.sequence, 0x0708, "sequence 0x%04x, want 0x0708", a.sequence);
    zassert_equal(a.temp_centi_c, 0, "temp %d, want 0", a.temp_centi_c);
    zassert_equal(a.a_rms_mm_s2, 0, "a_rms %d, want 0", a.a_rms_mm_s2);
    zassert_equal(a.battery_mv, 0, "battery %d mV, want 0", a.battery_mv);
    zassert_equal(a.reject, 0, "reject %u, want 0", a.reject);
    zassert_equal(a.record_crc16, 0, "crc 0x%04x, want 0", a.record_crc16);
}

ZTEST(packet, test_round_trip)
{
    struct packet a, b;
    uint8_t buf[PACKET_SIZE];

    mk_pkt(&a);
    zassert_equal(packet_serialize(&a, buf), PACKET_SIZE, "serialize did not write %d bytes",
                  PACKET_SIZE);
    zassert_ok(packet_parse(buf, sizeof(buf), &b), "parse of a serialized packet failed");
    a.record_crc16 = b.record_crc16;
#define CHECK(name, type, scale, unit)                                                             \
    zassert_equal(a.name, b.name, #name " %d after the round trip, want %d", (int)b.name,          \
                  (int)a.name);
    PACKET_FIELDS(CHECK)
#undef CHECK
}

ZTEST(packet, test_golden_offsets)
{
    const struct packet pkt = {
        .version = 3,
        .session_id = 0x0708,
        .timestamp_s = 0x090A0B0C,
        .sequence = 0x0D0E,
        .temp_centi_c = 0x1112,
        .a_rms_mm_s2 = 0x1314,
        .battery_mv = 0x1516,
        .reject = 0x17,
    };
    const uint8_t want[PACKET_SIZE] = { 0x03, 0x08, 0x07, 0x0C, 0x0B, 0x0A, 0x09, 0x0E, 0x0D,
                                        0x12, 0x11, 0x14, 0x13, 0x16, 0x15, 0x17, 0xEC, 0xAD };
    uint8_t b[PACKET_SIZE];

    packet_serialize(&pkt, b);
    zassert_mem_equal(b, want, sizeof(want),
                      "the golden packet differs from GOLDEN in ble_decode.py");
}

ZTEST(packet, test_parse_rejects)
{
    struct packet a, b;
    uint8_t buf[PACKET_SIZE];

    mk_pkt(&a);
    packet_serialize(&a, buf);
    memset(&b, 0xA5, sizeof(b));
    zassert_equal(packet_parse(buf, PACKET_SIZE - 1, &b), -EMSGSIZE,
                  "parse of %d bytes did not return -EMSGSIZE", PACKET_SIZE - 1);
    zassert_equal(packet_parse(buf, PACKET_SIZE + 1, &b), -EMSGSIZE,
                  "parse of %d bytes did not return -EMSGSIZE", PACKET_SIZE + 1);
    buf[4] ^= 0x04;
    zassert_equal(packet_parse(buf, PACKET_SIZE, &b), -EBADMSG,
                  "parse with a flipped bit did not return -EBADMSG");
    zassert_equal(b.version, 0xA5, "pkt changed on a failed parse");
}

ZTEST(packet, test_fragments)
{
    struct packet a;
    uint8_t pkt[PACKET_SIZE], out[PACKET_SIZE + 20], f[FRAG_BUF_LEN];
    size_t n, w;

    mk_pkt(&a);
    packet_serialize(&a, pkt);

    zassert_ok(packet_frag_count(PACKET_SIZE, 20, &n), "count at ATT 20 failed");
    zassert_equal(n, 2, "%zu fragments at ATT 20, want 2", n);
    assert_frag_len(pkt, 0, 20, 20);
    assert_frag_len(pkt, 1, 20, 10);
    zassert_equal(packet_frag_build(pkt, PACKET_SIZE, 1, 2, 2, 20, f, &w), -EINVAL,
                  "fragment 2 of 2 did not return -EINVAL");
    zassert_equal(reassemble(pkt, PACKET_SIZE, 20, out), PACKET_SIZE,
                  "ATT 20 reassembled to another length");
    zassert_mem_equal(out, pkt, PACKET_SIZE, "ATT 20 reassembled to other bytes");

    zassert_ok(packet_frag_count(PACKET_SIZE, 12, &n), "count at ATT 12 failed");
    zassert_equal(n, 3, "%zu fragments at ATT 12, want 3", n);
    assert_frag_len(pkt, 0, 12, 12);
    assert_frag_len(pkt, 1, 12, 12);
    assert_frag_len(pkt, 2, 12, 12);
    w = 12;
    zassert_equal(packet_frag_build(pkt, PACKET_SIZE, 1, 2, 3, 12, f, &w), -EINVAL,
                  "fragment 3 of 3 did not return -EINVAL");
    zassert_equal(reassemble(pkt, PACKET_SIZE, 12, out), PACKET_SIZE,
                  "ATT 12 reassembled to another length");
    zassert_mem_equal(out, pkt, PACKET_SIZE, "ATT 12 reassembled to other bytes");

    zassert_equal(packet_frag_count(PACKET_SIZE, PACKET_FRAG_HDR_LEN, &n), -EMSGSIZE,
                  "count at ATT %d (header only) did not return -EMSGSIZE", PACKET_FRAG_HDR_LEN);
    zassert_equal(packet_frag_count(PACKET_SIZE, 0, &n), -EMSGSIZE,
                  "count at ATT 0 did not return -EMSGSIZE");
    zassert_equal(packet_frag_build(pkt, PACKET_SIZE, 1, 2, 0, PACKET_FRAG_HDR_LEN, f, &w),
                  -EMSGSIZE, "build at ATT %d did not return -EMSGSIZE", PACKET_FRAG_HDR_LEN);
    zassert_equal(packet_frag_count(300, 7, &n), -EMSGSIZE,
                  "count of 300 fragments did not return -EMSGSIZE");
    zassert_equal(packet_frag_count(0, 20, &n), -EMSGSIZE,
                  "count of 0 bytes did not return -EMSGSIZE");
    zassert_equal(n, 3, "count changed on a failed call");
    zassert_equal(w, 12, "out_len changed on a failed build");
}

ZTEST(packet, test_frag_count_extreme_sizes)
{
    size_t n = 7;

    zassert_ok(packet_frag_count(PACKET_SIZE, SIZE_MAX, &n), "count at ATT SIZE_MAX failed");
    zassert_equal(n, 1, "%zu fragments at ATT SIZE_MAX, want 1", n);

    n = 7;
    zassert_equal(packet_frag_count(SIZE_MAX, PACKET_FRAG_HDR_LEN + 1, &n), -EMSGSIZE,
                  "count of SIZE_MAX bytes did not return -EMSGSIZE");
    zassert_equal(n, 7, "count changed on a failed call");
}
