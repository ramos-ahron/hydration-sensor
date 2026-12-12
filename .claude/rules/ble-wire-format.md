---
paths:
  - "firmware/src/ble/**"
  - "firmware/src/storage/**"
  - "firmware/tools/ble_decode.py"
  - "firmware/src/crash/crash_report.*"
  - "firmware/tools/crash_decode.py"
---

# The BLE wire format

- The firmware header is the single source of a wire format.
  Host tools (`firmware/tools/`) read the layout constants from it, as `ble_decode.py` reads
  `PACKET_FIELDS`, `PACKET_VERSION`, `PACKET_CRC_INIT` and `PACKET_FRAG_HDR_LEN` from
  `ble/packet.h`, `RECORD_UUID_VAL` from `ble/ble_service.c` and `CONFIG_BT_DEVICE_NAME` from
  `prj.conf`.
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

## The Crash report format

- `CRASH_REPORT_FIELDS` in `crash/crash_report.h` is the only definition of the Crash report and
  Failure report layout. Each row is `X(name, wire type, count)`, in wire order; the log text and
  a CRC-32 follow the rows.
  `crash_decode.py` reads the rows, `CRASH_REPORT_VERSION`, `CRASH_REPORT_LOG_LEN`,
  `CRASH_REPORT_CRC_INIT` and the `CRASH_KIND_*` and `CRASH_INIT_STEP_*` values from the header.
- A change to the layout raises `CRASH_REPORT_VERSION` and changes, in the same commit, the
  golden bytes of `test_report_encodes_to_the_golden_bytes` in `tests/crash`, `GOLDEN_HEX` in
  `crash_decode.py`, and the fixed-size `BUILD_ASSERT` in `crash_report.c`.
  Then `python firmware/tools/crash_decode.py --selftest` must print `selftest ok`.
- The decoder refuses a report in another version. A device that holds a report in an older
  version shows it as unreadable until `hs crash clear`.
