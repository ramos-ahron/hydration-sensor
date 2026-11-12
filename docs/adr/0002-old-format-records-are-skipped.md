# Old-format records are skipped, not converted

The **Uplink** skips every **Record** that fails to parse, including valid records in packet v1 (11 bytes) or v2 (17 bytes).
It does not convert them to the current format, although the version byte, the length and the CRC can tell an old record from a corrupt one.
We chose this because no field device holds old-format records: the only device is the development kit, and its old records are test data.

Revisit this decision before the first device ships that holds **Records** written in an older packet format.
