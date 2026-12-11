import argparse
import asyncio
import binascii
import dataclasses
import pathlib
import re
import struct
import sys
import tempfile

SRC_DIR = pathlib.Path(__file__).resolve().parent.parent / "src"
RECORD_HEADER = SRC_DIR / "ble/packet.h"
SERVICE_SOURCE = SRC_DIR / "ble/ble_service.c"
PRJ_CONF = SRC_DIR.parent / "prj.conf"

REPAIR_WAIT_S = 60
REPAIR_RETRY_S = 2
CONNECT_ATTEMPTS = 3
RETRY_SCAN_S = 10
BOND_MISMATCH_TEXT = "Unreachable"

FRAGMENT_HEADER = struct.Struct("<HHBB")

WIRE_FORMAT = {"u8": "B", "u16": "H", "i16": "h", "u32": "I"}

FIELD_ROW = re.compile(
    r'^\s*X\((\w+),\s*(\w+),\s*(-?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?),\s*"([^"]*)"\)\s*\\?\s*$'
)

RECORD_UUID_DEFINE = re.compile(
    r"#define RECORD_UUID_VAL\s+BT_UUID_128_ENCODE\(\s*0x([0-9A-Fa-f]{8}),\s*0x([0-9A-Fa-f]{4}),"
    r"\s*0x([0-9A-Fa-f]{4}),\s*0x([0-9A-Fa-f]{4}),\s*0x([0-9A-Fa-f]{12})\s*\)"
)

DEVICE_NAME_SETTING = re.compile(r'^CONFIG_BT_DEVICE_NAME="([^"]+)"\s*$', re.MULTILINE)

NA_I16 = -32768

SEQUENCE_MASK = 0xFFFF
HALF_SEQUENCE_RANGE = 0x8000


@dataclasses.dataclass(frozen=True)
class Field:
    name: str
    wire_type: str
    scale: float
    unit: str


@dataclasses.dataclass(frozen=True)
class Table:
    version: int
    fields: list[Field]
    crc_seed: int


def load_table(path=RECORD_HEADER):
    text = path.read_text()
    version = re.search(r"#define PACKET_VERSION\s+(\d+)", text)
    crc_seed = re.search(r"#define PACKET_CRC_INIT\s+(0x[0-9A-Fa-f]+)u?\b", text)
    frag_hdr_len = re.search(r"#define PACKET_FRAG_HDR_LEN\s+(\d+)", text)
    fields = []
    for line in text.splitlines():
        row = FIELD_ROW.match(line)
        if row:
            name, wire_type, scale, unit = row.groups()
            fields.append(Field(name, wire_type, float(scale), unit))
    if not (version and crc_seed and frag_hdr_len and fields):
        sys.exit(f"cannot parse the version, CRC seed, fragment header or field table from {path}")
    if int(frag_hdr_len.group(1)) != FRAGMENT_HEADER.size:
        sys.exit(
            f"PACKET_FRAG_HDR_LEN is {frag_hdr_len.group(1)} in {path}, but this script "
            f"reads a {FRAGMENT_HEADER.size}-byte fragment header"
        )
    return Table(int(version.group(1)), fields, int(crc_seed.group(1), 16))


def load_record_uuid(path=SERVICE_SOURCE):
    match = RECORD_UUID_DEFINE.search(path.read_text())
    if not match:
        sys.exit(f"cannot parse RECORD_UUID_VAL from {path}")
    return "-".join(match.groups()).lower()


def load_device_name(path=PRJ_CONF):
    match = DEVICE_NAME_SETTING.search(path.read_text())
    if not match:
        sys.exit(f"cannot parse CONFIG_BT_DEVICE_NAME from {path}")
    return match.group(1)


def record_format(fields):
    return "<" + "".join(WIRE_FORMAT[field.wire_type] for field in fields)


def record_crc(body, seed):
    return binascii.crc_hqx(body, seed)


def decode(table, data):
    fmt = record_format(table.fields)
    size = struct.calcsize(fmt)
    if len(data) != size:
        raise ValueError(f"got {len(data)} B, table says {size} B")
    values = struct.unpack(fmt, data)
    raw = {}
    for field, value in zip(table.fields, values, strict=False):
        raw[field.name] = value
    want = record_crc(data[:-2], table.crc_seed)
    if raw["record_crc16"] != want:
        raise ValueError(
            f"CRC mismatch: record has 0x{raw['record_crc16']:04x}, computed 0x{want:04x}"
        )
    return raw


def format_value(field, value):
    if field.wire_type == "i16" and value == NA_I16:
        return "n/a"
    text = str(value) if field.scale == 1 else str(round(value * field.scale, 6))
    return f"{text} {field.unit}" if field.unit else text


def format_record(fields, raw):
    return "  ".join(f"{field.name}={format_value(field, raw[field.name])}" for field in fields)


class Reassembler:
    def __init__(self):
        self.parts = {}
        self.dropped = 0

    def feed(self, data):
        if len(data) < FRAGMENT_HEADER.size + 1:
            raise ValueError(f"fragment of {len(data)} B, need at least {FRAGMENT_HEADER.size + 1}")
        session, sequence, index, count = FRAGMENT_HEADER.unpack_from(data)
        if count == 0 or index >= count:
            raise ValueError(f"bad fragment index {index} of count {count}")
        key = (session, sequence)
        if key not in self.parts:
            self.dropped += len(self.parts)
            self.parts = {key: (count, {})}
        expected_count, received = self.parts[key]
        if count != expected_count:
            raise ValueError(
                f"fragment count {count} differs from {expected_count} "
                f"for session {session} seq {sequence}"
            )
        received.setdefault(index, bytes(data[FRAGMENT_HEADER.size :]))
        if len(received) < expected_count:
            return None
        del self.parts[key]
        return b"".join(received[i] for i in range(expected_count))


def bond_mismatch(why):
    return BOND_MISMATCH_TEXT in why


def gap(last, session, sequence):
    previous = last.get(session)
    if previous is None:
        last[session] = sequence
        return None
    step = (sequence - previous) & SEQUENCE_MASK
    if step < HALF_SEQUENCE_RANGE:
        last[session] = sequence
    if 1 < step < HALF_SEQUENCE_RANGE:
        return f"GAP: session {session} sequence {previous} -> {sequence}"
    return None


async def run(name, record_uuid, count):
    from bleak import BleakClient, BleakScanner
    from bleak.exc import BleakError

    table = load_table()
    version, fields = table.version, table.fields
    print(f"table v{version}: {', '.join(field.name for field in fields)}")
    device = await BleakScanner.find_device_by_name(name, timeout=30)
    if device is None:
        sys.exit(f"no device named {name!r} found")
    print(f"found {device.name} {device.address}")

    done = asyncio.Event()
    reassembler = Reassembler()
    last_sequence: dict[int, int] = {}
    received = gaps = bad = 0

    def on_notify(_, data: bytearray):
        nonlocal received, gaps, bad
        try:
            record = reassembler.feed(bytes(data))
            if record is None:
                return
            raw = decode(table, record)
            line = format_record(fields, raw)
        except Exception as e:
            bad += 1
            why = e if isinstance(e, ValueError) else repr(e)
            print(f"BAD: {why} [{bytes(data).hex()}]", flush=True)
            return
        if raw["version"] != version:
            print(f"WARNING: record v{raw['version']} but table is v{version}")
        gap_message = gap(last_sequence, raw["session_id"], raw["sequence"])
        if gap_message:
            print(gap_message)
            gaps += 1
        received += 1
        print(f"#{received} [{record.hex()}]  {line}", flush=True)
        if count and received >= count:
            done.set()

    live = False

    def on_disconnect(_):
        if live and not done.is_set():
            print("link dropped by the device", flush=True)
        done.set()

    async def session(device):
        nonlocal live
        done.clear()
        try:
            async with BleakClient(
                device, disconnected_callback=on_disconnect, pair=True
            ) as client:
                await client.start_notify(record_uuid, on_notify)
                live = True
                print(f"connected, MTU {client.mtu_size}", flush=True)
                await done.wait()
        except (TimeoutError, BleakError, OSError) as e:
            if live:
                raise
            return str(e) or type(e).__name__
        finally:
            live = False
        return None

    why = await session(device)
    for _ in range(CONNECT_ATTEMPTS - 1):
        if why is None:
            break
        print(f"connect failed ({why}). Trying again in {REPAIR_RETRY_S} s.", flush=True)
        await asyncio.sleep(REPAIR_RETRY_S)
        found = await BleakScanner.find_device_by_name(name, timeout=RETRY_SCAN_S)
        if found is None:
            break
        why = await session(found)
    if why is not None and not bond_mismatch(why):
        sys.exit(
            f"connect failed ({why}). The host bond is kept. "
            "Wake the device, keep it in range, then run again."
        )
    if why is not None:
        print(
            f"connect failed ({why}). The bonds on the host and the device do not match. "
            "Removing the host bond.",
            flush=True,
        )
        try:
            await BleakClient(device).unpair()
        except (BleakError, NotImplementedError, OSError) as e:
            sys.exit(
                f"unpair failed ({e}). Remove the device in the host Bluetooth "
                "settings, long-press the device, then run again."
            )
        print(
            f"Long-press the device to open pairing (blue SLOW). Trying for {REPAIR_WAIT_S} s.",
            flush=True,
        )
        loop = asyncio.get_running_loop()
        deadline = loop.time() + REPAIR_WAIT_S
        while why is not None and loop.time() < deadline:
            await asyncio.sleep(REPAIR_RETRY_S)
            found = await BleakScanner.find_device_by_name(
                name, timeout=max(1.0, deadline - loop.time())
            )
            if found is not None:
                why = await session(found)
        if why is not None:
            sys.exit(
                f"pairing failed ({why}). If the device still refuses, run "
                "'hs ble unpair' on the device shell, long-press the device, then run "
                "again."
            )
    print(
        f"disconnected after {received} records, {gaps} sequence gaps, "
        f"{reassembler.dropped} dropped partials, {bad} bad"
    )
    if count and received < count:
        sys.exit(1)


GOLDEN = "0308070c0b0a090e0d12111413161517ecad"


def raises_value_error(fn, *args):
    try:
        fn(*args)
    except ValueError:
        return True
    return False


def fragment(session, sequence, index, count, payload):
    return FRAGMENT_HEADER.pack(session, sequence, index, count) + payload


def sample_value(index, field):
    if field.name == "version":
        return 1
    if field.wire_type == "i16":
        return -100 - index
    if field.wire_type == "u8":
        return 10 + index
    return 1000 + index


def test_table_shape(table):
    fields = table.fields
    size = struct.calcsize(record_format(fields))
    names = [field.name for field in fields]
    assert table.version == 3 and len(fields) == 9 and size == 18, (
        table.version,
        len(fields),
        size,
    )
    assert names == [
        "version",
        "session_id",
        "timestamp_s",
        "sequence",
        "temp_centi_c",
        "a_rms_mm_s2",
        "battery_mv",
        "reject",
        "record_crc16",
    ], names
    assert all(field.wire_type in WIRE_FORMAT for field in fields)
    assert table.crc_seed == 0xFFFF, hex(table.crc_seed)


def test_crc(table):
    assert record_crc(b"123456789", table.crc_seed) == 0x29B1


def test_round_trip(table):
    body_fields = table.fields[:-1]
    values = []
    for index, field in enumerate(body_fields):
        values.append(sample_value(index, field))
    body = struct.pack(record_format(body_fields), *values)
    crc = record_crc(body, table.crc_seed)
    raw = decode(table, body + struct.pack("<H", crc))
    assert list(raw.values()) == [*values, crc], raw


def test_golden(table):
    raw = decode(table, bytes.fromhex(GOLDEN))
    want = {
        "version": 3,
        "session_id": 0x0708,
        "timestamp_s": 0x090A0B0C,
        "sequence": 0x0D0E,
        "temp_centi_c": 0x1112,
        "a_rms_mm_s2": 0x1314,
        "battery_mv": 0x1516,
        "reject": 0x17,
        "record_crc16": 0xADEC,
    }
    assert raw == want, raw
    line = format_record(table.fields, raw)
    assert line == (
        "version=3  session_id=1800  timestamp_s=151653132 s  sequence=3342  "
        "temp_centi_c=43.7 C  a_rms_mm_s2=4.884 m/s^2  battery_mv=5398 mV  "
        "reject=23  record_crc16=44524"
    ), line


def test_bad_records(table):
    golden = bytes.fromhex(GOLDEN)
    flipped = bytearray(golden)
    flipped[4] ^= 0x04
    assert raises_value_error(decode, table, bytes(flipped))
    assert raises_value_error(decode, table, golden[:-1])
    assert raises_value_error(decode, table, golden + b"\x00")


def test_row_regex():
    for scale in ("1", "0.01", "-0.5", "1e-3", "2.5E+2", ".1"):
        row = FIELD_ROW.match(f'    X(f, i16, {scale}, "ohm") \\')
        assert row and float(row.group(3)) == float(scale), scale
    assert not FIELD_ROW.match("    X(f, u8, 1) \\")


def test_header_constants(tmp_dir):
    bad = tmp_dir / "packet.h"
    bad.write_text(
        RECORD_HEADER.read_text().replace(
            "#define PACKET_FRAG_HDR_LEN 6", "#define PACKET_FRAG_HDR_LEN 7"
        )
    )
    try:
        load_table(bad)
    except SystemExit:
        return
    raise AssertionError("load_table() accepted PACKET_FRAG_HDR_LEN 7")


def test_firmware_constants(tmp_dir):
    uuid = load_record_uuid()
    if not re.fullmatch(r"[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}", uuid):
        raise AssertionError(f"load_record_uuid() gave {uuid!r}, not a UUID")
    if not load_device_name():
        raise AssertionError("load_device_name() gave an empty name")
    source = tmp_dir / "ble_service.c"
    source.write_text(
        "#define RECORD_UUID_VAL BT_UUID_128_ENCODE(0x0A0B0C0D, 0x1111, 0x2222, 0x3333, "
        "0x444455556666)\n"
    )
    uuid = load_record_uuid(source)
    if uuid != "0a0b0c0d-1111-2222-3333-444455556666":
        raise AssertionError(f"load_record_uuid() gave {uuid!r} for a known define")
    conf = tmp_dir / "prj.conf"
    conf.write_text('CONFIG_BT=y\nCONFIG_BT_DEVICE_NAME="Bench 2"\n')
    if load_device_name(conf) != "Bench 2":
        raise AssertionError("load_device_name() did not read CONFIG_BT_DEVICE_NAME")
    for loader, path in ((load_record_uuid, conf), (load_device_name, source)):
        try:
            loader(path)
        except SystemExit:
            continue
        raise AssertionError(f"{loader.__name__}() accepted {path.name} with no such value")


def test_reassembly():
    golden = bytes.fromhex(GOLDEN)
    assert len(fragment(0x0708, 0x0D0E, 0, 2, golden[:14])) == 20
    assert len(fragment(0x0708, 0x0D0E, 1, 2, golden[14:])) == 10
    frags = [
        fragment(0x0708, 0x0D0E, index, 3, golden[index * 6 : (index + 1) * 6])
        for index in range(3)
    ]
    assert [len(f) for f in frags] == [12, 12, 12]
    for order in ((0, 1, 2), (2, 0, 1), (1, 2, 1, 0)):
        reassembler, record = Reassembler(), None
        for index in order:
            record = reassembler.feed(frags[index]) or record
        assert record == golden and reassembler.dropped == 0, order
    assert Reassembler().feed(fragment(1, 2, 0, 1, golden)) == golden

    reassembler = Reassembler()
    assert reassembler.feed(frags[0]) is None
    assert reassembler.feed(fragment(7, 259, 0, 2, b"xx")) is None and reassembler.dropped == 1
    assert reassembler.feed(fragment(7, 259, 1, 2, b"yy")) == b"xxyy" and reassembler.dropped == 1

    for bad in (frags[0][:6], fragment(1, 2, 3, 3, b"x"), fragment(1, 2, 0, 0, b"x")):
        assert raises_value_error(Reassembler().feed, bad)


def test_bond_mismatch():
    mismatch = "Could not start notify on 0011: Unreachable"
    assert bond_mismatch(mismatch), mismatch
    for why in ["TimeoutError", "Device with address 84:FD:D1:E7:D5:64 was not found.", ""]:
        assert not bond_mismatch(why), why


def test_gaps():
    last: dict[int, int] = {}
    messages = [
        gap(last, 1, 10),
        gap(last, 1, 11),
        gap(last, 1, 14),
        gap(last, 1, 12),
        gap(last, 2, 0),
    ]
    found = [message is not None for message in messages]
    assert found == [False, False, True, False, False], messages
    assert gap({1: 10}, 1, 12) == "GAP: session 1 sequence 10 -> 12"
    assert gap({1: 65535}, 1, 1) == "GAP: session 1 sequence 65535 -> 1"
    assert gap({1: 65535}, 1, 0) is None
    for message in messages:
        if message:
            print(message)


def selftest():
    table = load_table()
    test_table_shape(table)
    test_crc(table)
    test_round_trip(table)
    test_golden(table)
    test_bad_records(table)
    test_row_regex()
    with tempfile.TemporaryDirectory() as tmp_dir:
        test_header_constants(pathlib.Path(tmp_dir))
        test_firmware_constants(pathlib.Path(tmp_dir))
    test_reassembly()
    test_gaps()
    test_bond_mismatch()
    size = struct.calcsize(record_format(table.fields))
    print(
        f"selftest ok: v{table.version}, {size} B, {len(table.fields)} fields, crc, golden, "
        "firmware constants, reassembly, gaps, bond mismatch"
    )


def main():
    parser = argparse.ArgumentParser(
        description="Connect to the hydration sensor over BLE and decode its records (packet v3)."
    )
    parser.add_argument("--name", help="device name (default: CONFIG_BT_DEVICE_NAME in prj.conf)")
    parser.add_argument("--count", type=int, default=0, help="stop after N records (0 = forever)")
    parser.add_argument("--hex", help="decode one serialized record given as hex")
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args()
    if args.selftest:
        selftest()
    elif args.hex is not None:
        table = load_table()
        try:
            data = bytes.fromhex("".join(args.hex.split()))
            print(format_record(table.fields, decode(table, data)))
        except ValueError as e:
            sys.exit(f"error: {e}")
    else:
        asyncio.run(run(args.name or load_device_name(), load_record_uuid(), args.count))


if __name__ == "__main__":
    main()
