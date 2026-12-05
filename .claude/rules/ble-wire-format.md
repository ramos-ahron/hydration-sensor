---
paths:
  - "firmware/src/ble/**"
  - "firmware/src/storage/**"
  - "firmware/tools/ble_decode.py"
---

# The BLE wire format

- The firmware header is the single source of a wire format.
  Host tools (`firmware/tools/`) read the layout constants from it, as `ble_decode.py` reads
  `PACKET_FIELDS`, `PACKET_VERSION`, `PACKET_CRC_INIT` and `PACKET_FRAG_HDR_LEN` from
  `ble/packet.h`.
  Do not copy a layout constant into a tool. When a tool must still hold a copy, it MUST check
  the copy against the header and stop on a mismatch.
- `ble_decode.py` reads `ble/packet.h` as text, so any change to `packet.h` runs
  `python firmware/tools/ble_decode.py --selftest`, which must print `selftest ok`.
- `PACKET_FIELDS` is the only definition of the layout. Each row is
  `X(name, wire type, scale, unit)`, in wire order, and it generates the struct, `PACKET_SIZE`,
  the serializer and the parser.
  A change to it also changes the packet table in `firmware/README.md`, the golden bytes of
  `test_golden_offsets` in `tests/packet`, and the `GOLDEN` packet of the decoder selftest, in
  the same commit.
- The Uplink skips a Record in an older packet format and does not convert it. Change that before
  a device ships that holds Records in an older format.
- The Uplink sends each Record at least once, oldest first, one in flight at a time. The laptop
  can receive a Record twice; a lost Record costs more than a duplicate.
- The board sends only on an encrypted link whose central wrote the record CCC on this
  connection. A CCC restored from the bond does not count.
