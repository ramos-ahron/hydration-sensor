# The packet layout lives in one field table

`PACKET_FIELDS` in `firmware/src/ble/packet.h` is the only definition of the packet layout.
Each row is `X(name, wire type, scale, unit)`, and the order of the rows is the order on the wire.
The wire type is `u8`, `u16`, `i16` or `u32`, and it sets the size and the C type of the field.
The real value is the raw integer times the scale, in the unit of the row.
The firmware does not use the scale and the unit, but a host decoder does.
The table makes the struct members, `PACKET_SIZE`, the serializer and the parser, so these four cannot disagree.
`firmware/tools/ble_decode.py` reads the table, `PACKET_VERSION`, `PACKET_CRC_INIT` and `PACKET_FRAG_HDR_LEN` from the header as text, so the decoder has no field list of its own.

In live mode, the decoder catches every exception from one notification, prints the fragment as `BAD`, and continues.
A bad **Record** must not stop the notification callback, because then the decoder receives nothing more.

Rules for a change to the table:

- Keep one row on each line, because `ble_decode.py` reads the rows line by line.
- Increase `PACKET_VERSION` for each change to the rows (old versions are not converted, see ADR 0002).
- Keep `record_crc16` as the last row. `packet_serialize()` writes the table, and then writes the CRC over the last 2 bytes, so the CRC covers every byte before it.

The firmware writes the fields one at a time, little-endian, in table order.
It never sends `struct packet` as it is in memory, because the compiler can add padding between the members.

The meaning of the fields that the table cannot show:

- `INT16_MIN` in an `i16` field means that the value is not available. The pipeline puts it in each value that a measurement step did not read, and a **Reject** keeps it.
- `session_id` is the boot counter (`record_session_id()`), and `timestamp_s` is the time since boot in seconds. The device has no wall clock, so `(session_id, timestamp_s)` puts packets in order across boots.
- `sequence` is the **Record** ID from `record_put()`. It increases by 1 for each **Record** and wraps at 65536.
- `a_rms_mm_s2` is in mm/s^2 and is limited to `INT16_MAX`. `sensor_get_motion()` gives m/s^2, and the pipeline converts the value.
- `reject` is a `pipeline_reject_e`, and 0 (`PIPELINE_REJECT_NONE`) means that the measurement is accepted.

Each BLE notification carries one fragment.
Each fragment starts with the `PACKET_FRAG_HDR_LEN`-byte header, also when the packet fits in one fragment, so a receiver has one code path.
The receiver joins the fragments that have the same `(session_id, sequence)` in index order.
The fragment count is 1 byte, so a packet can have 255 fragments or fewer.
`packet_frag_count()` calculates the count as `(pkt_len - 1) / chunk + 1` and not with `DIV_ROUND_UP()`, because the addition in `DIV_ROUND_UP()` wraps to 0 for an ATT payload near `SIZE_MAX`.

Revisit this decision if the packet must carry a field that the four wire types cannot hold, or if a field must have a variable length.
