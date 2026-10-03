"""Generate the small, fully synthetic ASAM MDF4 (.mf4) fixtures used by test/tst_fileio.cpp.

Re-run (from any directory; the files are written next to this script):

    py -3.12 test/data/mdf4/make_fixtures.py            # regenerate every fixture + expected listing
    py -3.12 test/data/mdf4/make_fixtures.py --check    # only re-read the committed files and compare

Pinned toolchain (the one the committed files were made with):
    Python 3.12, asammdf 8.2.9, python-can 4.6.1, numpy 2.2.6
Other versions will most likely work but can lay files out differently, so regenerating refuses to
run against anything else unless --any-version is given. --check runs with any version, but counts
a reader that cannot read a fixture (python-can before 4.6 cannot read several) as a failure.

Nothing in here comes from a real recording. Every frame is written out literally below.

Fixtures (each is a few KB):
  pycan_mixed.mf4                python-can can.io.MF4Writer, 0-based BusChannel (channel 0 and 1),
                                 std/ext IDs, remote frame (DLC 4), 64 byte FD with BRS, 12 byte FD
                                 without BRS (ESI set), a Tx frame and an error frame.
                                 HD start is a NAIVE wall clock time, so HD time_flags = 1 (local time).
  asammdf_420_remote_master.mf4  pycan_mixed.mf4 converted by asammdf to MDF 4.20 and saved with
                                 compression=2. asammdf moves each CAN group's time channel into a
                                 master-only channel group; the CAN CG gets cg_flags RemoteMaster (0x08)
                                 and a cg_cg_master link. Same frames and HD time as pycan_mixed.
  fd_dlc_table.mf4               asammdf CAN_DataFrame bus-logging group (CG flags BusEvent|PlainBusEvent,
                                 CAN bus source). DataLength holds the raw DLC code and carries a
                                 value-to-value table (cc_type 5, CANedge style: 0..8 -> 0..8,
                                 9..15 -> 12,16,20,24,32,48,64). DataBytes is a fixed 64 byte array whose
                                 unused tail is 0xEE filler. BusChannel is 1-based. EDL/BRS/ESI present.
  ide_before_id.mf4              asammdf CAN_DataFrame group whose channels are ordered BusChannel, IDE,
                                 ID, ... (1-based BusChannel). HD carries a +01:00 zone offset
                                 (time_flags = 2); the stored start time itself is UTC.
  no_ide_channel.mf4             asammdf CAN_DataFrame group with no IDE channel at all, so whether a frame
                                 is extended has to come from the ID value (0x7FF std, 0x800 ext).
  signals_only.mf4               ordinary signals (EngineSpeed, VehicleSpeed, ...) and no CAN groups. One
                                 channel is deliberately called CAN_DataFrame.IDLE_COUNTER to catch
                                 substring channel lookups.

For each CAN fixture <name>.expected.txt lists the frames as two independent readers (neither uses
mdflib) see them in the finished file: asammdf, reading every CAN_* channel with its conversion applied,
and python-can's MF4Reader. The two must agree except where noted in the file (python-can ignores the
DataLength conversion and defaults to extended IDs when there is no IDE channel), and the frames must
match what this script wrote. Columns are documented at the top of each expected file.

To keep re-runs byte-for-byte reproducible the file-history (FH) time that asammdf stamps with "now" is
overwritten with the HD start time after saving.
"""
import argparse
import datetime as dt
import os
import struct
import sys

import numpy as np

import asammdf
import can
from asammdf import MDF, Signal
from asammdf.blocks import v4_constants as v4c
from asammdf.blocks.conversion_utils import from_dict
from asammdf.blocks.v4_blocks import SourceInformation
from can.io.mf4 import MF4Reader, MF4Writer

HERE = os.path.dirname(os.path.abspath(__file__))
PINNED = {"asammdf": "8.2.9", "python-can": "4.6.1"}
FD_LEN = [0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 20, 24, 32, 48, 64]
CAN_SOURCE = SourceInformation(source_type=v4c.SOURCE_BUS, bus_type=v4c.BUS_TYPE_CAN)
HEADER = "abs_us_utc,rel_us,bus,id,ext,type,fd,brs,esi,dir,len,payload"

# pycan_mixed: naive (no zone) start time -> asammdf sets HD time_flags = FLAG_HD_LOCAL_TIME
PYCAN_START = dt.datetime(2024, 6, 15, 10, 20, 30)
# asammdf built fixtures: zone aware start times -> HD time_flags = FLAG_HD_TIME_OFFSET_VALID
FD_TABLE_START = dt.datetime(2023, 11, 14, 22, 13, 20, tzinfo=dt.timezone.utc)  # 1700000000 s
IDE_FIRST_START = dt.datetime(2024, 1, 2, 4, 4, 5, tzinfo=dt.timezone(dt.timedelta(hours=1)))  # 03:04:05Z
NO_IDE_START = dt.datetime(2023, 11, 14, 22, 13, 20, tzinfo=dt.timezone.utc)


def pattern(length, seed):
    return bytes(((i * 13 + seed * 7 + 1) & 0xFF) for i in range(length))


def path(name):
    return os.path.join(HERE, name)


def expected_name(name):
    return os.path.splitext(name)[0] + ".expected.txt"


# ---------------------------------------------------------------------------------------------------
# raw block helpers (no asammdf)
# ---------------------------------------------------------------------------------------------------

def _block(buf, addr):
    bid, _, length, nlinks = struct.unpack_from("<4sIQQ", buf, addr)
    links = struct.unpack_from("<%dQ" % nlinks, buf, addr + 24)
    return bid, links, addr + 24 + 8 * nlinks


def pin_file_history_time(name):
    """Replace the FH 'now' timestamps with the HD start time so reruns are reproducible."""
    buf = bytearray(open(path(name), "rb").read())
    bid, hd_links, hd_data = _block(buf, 64)
    assert bid == b"##HD", bid
    start_ns, tz, dst, tflags = struct.unpack_from("<QhhB", buf, hd_data)
    fh = hd_links[1]
    while fh:
        bid, fh_links, fh_data = _block(buf, fh)
        assert bid == b"##FH", bid
        struct.pack_into("<QhhB", buf, fh_data, start_ns, tz, dst, tflags)
        fh = fh_links[0]
    open(path(name), "wb").write(bytes(buf))


def hd_time_fields(name):
    """(abs_time_ns, tz_offset_min, dst_offset_min, time_flags) straight from the HD block."""
    buf = open(path(name), "rb").read()
    _, _, hd_data = _block(buf, 64)
    return struct.unpack_from("<QhhB", buf, hd_data)


def channel_groups(name):
    """[(channel names in order, cg_flags, has cg_cg_master link)] for every CG, from the raw blocks."""
    buf = open(path(name), "rb").read()
    out = []
    _, hd_links, _ = _block(buf, 64)
    dg = hd_links[0]
    while dg:
        _, dg_links, _ = _block(buf, dg)
        cg = dg_links[1]
        while cg:
            _, cg_links, cg_data = _block(buf, cg)
            flags = struct.unpack_from("<H", buf, cg_data + 16)[0]
            names = []

            def walk(cn):
                while cn:
                    _, cn_links, _ = _block(buf, cn)
                    _, _, tx_data = _block(buf, cn_links[2])
                    names.append(buf[tx_data:buf.index(b"\0", tx_data)].decode())
                    if cn_links[1] and _block(buf, cn_links[1])[0] == b"##CN":
                        walk(cn_links[1])
                    cn = cn_links[0]

            walk(cg_links[1])
            out.append((names, flags, len(cg_links) > 6 and cg_links[6] != 0))
            cg = cg_links[0]
        dg = dg_links[0]
    return out


# ---------------------------------------------------------------------------------------------------
# independent readers -> rows in the expected-file format
# ---------------------------------------------------------------------------------------------------

def make_row(abs_s, start_s, channel, cid, ext, typ, fd, brs, esi, rx, payload):
    return "%d,%d,%d,%X,%s,%s,%d,%d,%d,%s,%d,%s" % (
        int(round(abs_s * 1e6)), int(round((abs_s - start_s) * 1e6)), channel, cid, ext, typ,
        int(fd), int(brs), int(esi), "Rx" if rx else "Tx", len(payload), payload.hex().upper())


def read_asammdf(name):
    """Every bus-event CG holding CAN_DataFrame/CAN_RemoteFrame/CAN_ErrorFrame channels, each channel
    fetched on its own with raw=False so conversions (the DataLength table) are applied, and with the
    group's own time base (a remote master on 4.20 files)."""
    rows = []
    with MDF(path(name)) as mdf:
        start_s = mdf.header.start_time.timestamp()
        for gi, grp in enumerate(mdf.groups):
            if not grp.channel_group.flags & v4c.FLAG_CG_BUS_EVENT or not grp.channel_group.cycles_nr:
                continue
            names = {ch.name for ch in grp.channels}
            for kind, typ in (("CAN_DataFrame", "D"), ("CAN_RemoteFrame", "R"), ("CAN_ErrorFrame", "E")):
                if kind + ".BusChannel" not in names:
                    continue

                def get(field):
                    n = "%s.%s" % (kind, field)
                    return mdf.get(n, group=gi, raw=False) if n in names else None

                bus, cid, ide, dlc, dlen = get("BusChannel"), get("ID"), get("IDE"), get("DLC"), get("DataLength")
                data, dirn, edl, brs, esi = get("DataBytes"), get("Dir"), get("EDL"), get("BRS"), get("ESI")
                for i, t in enumerate(bus.timestamps):
                    if typ == "R":
                        payload = bytes(int(dlc.samples[i]))
                    elif data is not None:
                        payload = bytes(data.samples[i][: int(dlen.samples[i])].tolist())
                    else:
                        payload = b""
                    rows.append((float(t) + start_s, make_row(
                        float(t) + start_s, start_s, int(bus.samples[i]),
                        int(cid.samples[i]) & 0x1FFFFFFF if cid is not None else 0,
                        str(int(ide.samples[i])) if ide is not None else "?", typ,
                        edl is not None and int(edl.samples[i]), brs is not None and int(brs.samples[i]),
                        esi is not None and int(esi.samples[i]),
                        dirn is None or int(dirn.samples[i]) == 0, payload)))
    rows.sort(key=lambda r: r[0])
    return [r[1] for r in rows]


def read_python_can(name):
    rows = []
    with MF4Reader(path(name)) as reader:
        start_s = reader._mdf.header.start_time.timestamp()  # what MF4Reader anchors to
        for m in reader:
            typ = "E" if m.is_error_frame else ("R" if m.is_remote_frame else "D")
            payload = bytes(m.dlc) if typ == "R" else bytes(m.data)
            rows.append(make_row(m.timestamp, start_s, m.channel, m.arbitration_id, str(int(m.is_extended_id)),
                                 typ, m.is_fd, m.bitrate_switch, m.error_state_indicator, m.is_rx, payload))
    return rows


def write_expected(name, rows, note_lines):
    tns, tz, dst, tflags = hd_time_fields(name)
    with MDF(path(name)) as mdf:
        start = mdf.header.start_time
    lines = [
        "# Expected frames in %s" % name,
        "# Produced by independent readers (not mdflib): asammdf %s reading each CAN_* channel with conversions"
        % asammdf.__version__,
        "#   applied, cross-checked against python-can %s MF4Reader." % can.__version__,
        "# HD block: abs_time_ns=%d tz_offset_min=%d dst_offset_min=%d time_flags=%d (%s)"
        % (tns, tz, dst, tflags, {1: "LOCAL_TIME", 2: "TIME_OFFSET_VALID"}.get(tflags, "UTC")),
        "# Start time as asammdf reports it: %s" % start.isoformat(),
    ]
    if tflags & v4c.FLAG_HD_LOCAL_TIME:
        local = dt.datetime.fromtimestamp(start.timestamp()).astimezone()
        lines += [
            "# LOCAL_TIME: abs_time is a wall clock reading with no zone. asammdf/python-can turn it into UTC",
            "#   with the zone of the machine that reads the file, so abs_us_utc below is only right for the",
            "#   generating machine (%s, UTC%s on that date). Elsewhere expect" % (local.tzname(), local.strftime("%z")),
            "#   QDateTime(QDate(%d,%d,%d), QTime(%d,%d,%d) /*local time*/).toMSecsSinceEpoch()*1000 + rel_us."
            % (start.year, start.month, start.day, start.hour, start.minute, start.second),
        ]
    lines += ["# " + n for n in note_lines]
    lines += [
        "# Columns:",
        "#   abs_us_utc  absolute time, microseconds since the Unix epoch (UTC), as the reader computes it",
        "#   rel_us      microseconds after the HD start time",
        "#   bus         the raw BusChannel value stored in the file (= python-can 'channel'), see the note above",
        "#               for how SavvyCAN numbers it",
        "#   id          hex; ext 0/1 ('?' = the file does not say); type D=data R=remote E=error;",
        "#               fd (EDL) / brs / esi 0/1; dir Rx/Tx",
        "#   len         payload bytes (remote frames: requested DLC length, payload zero filled as SavvyCAN does)",
        HEADER,
    ] + rows
    with open(path(expected_name(name)), "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def read_expected(name):
    rows = []
    with open(path(expected_name(name))) as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith("#") and line != HEADER:
                rows.append(line)
    return rows


def differences(a, b, ignore_columns=()):
    """Row by row differences, optionally ignoring some columns (by header name)."""
    cols = HEADER.split(",")
    out = []
    if len(a) != len(b):
        return ["row count %d vs %d" % (len(a), len(b))]
    for i, (ra, rb) in enumerate(zip(a, b)):
        fa, fb = ra.split(","), rb.split(",")
        for c, (x, y) in enumerate(zip(fa, fb)):
            if cols[c] not in ignore_columns and x != y:
                out.append("row %d %s: %s vs %s" % (i, cols[c], x, y))
    return out


# ---------------------------------------------------------------------------------------------------
# 1. python-can writer
# ---------------------------------------------------------------------------------------------------

PYCAN_MESSAGES = [
    # timestamps are seconds after the HD start time
    can.Message(timestamp=0.001000, channel=0, arbitration_id=0x123, is_extended_id=False,
                data=bytes.fromhex("DEADBEEF")),
    can.Message(timestamp=0.002500, channel=1, arbitration_id=0x18FEF100, is_extended_id=True,
                data=bytes.fromhex("0102030405060708")),
    can.Message(timestamp=0.004000, channel=0, arbitration_id=0x7FF, is_extended_id=False,
                is_remote_frame=True, dlc=4),
    can.Message(timestamp=0.005125, channel=1, arbitration_id=0x321, is_extended_id=False,
                is_fd=True, bitrate_switch=True, data=pattern(64, 1)),
    can.Message(timestamp=0.006250, channel=0, arbitration_id=0x1ABCDE, is_extended_id=True,
                is_fd=True, bitrate_switch=False, error_state_indicator=True, data=pattern(12, 2)),
    can.Message(timestamp=0.007777, channel=1, arbitration_id=0x456, is_extended_id=False,
                is_rx=False, data=bytes.fromhex("A1B2C3")),
    can.Message(timestamp=0.009001, channel=1, arbitration_id=0, is_error_frame=True),
    can.Message(timestamp=0.123457, channel=0, arbitration_id=0x7E8, is_extended_id=False,
                data=bytes.fromhex("04410D3200000000")),
]


class FixedStartMF4Writer(MF4Writer):
    """python-can 4.6.1's MF4Writer anchors the file to datetime.now() and subtracts now.timestamp()
    from every message timestamp; it has no way to pass a start time. Pin both: the HD start becomes a
    fixed naive datetime, and message timestamps are taken as seconds after that start (so they are
    stored exactly, without cancelling two large floats)."""

    def __init__(self, file, start, **kwargs):
        super().__init__(file, **kwargs)
        self._mdf.header.start_time = start
        self._start_time = 0.0
        self.last_timestamp = 0.0


def make_pycan_mixed():
    name = "pycan_mixed.mf4"
    writer = FixedStartMF4Writer(path(name), PYCAN_START, compression_level=2)
    for m in PYCAN_MESSAGES:
        writer.on_message_received(m)
    writer.stop()
    pin_file_history_time(name)
    return name


def pycan_expected_rows():
    """What pycan_mixed.mf4 must contain, straight from PYCAN_MESSAGES."""
    start_s = PYCAN_START.timestamp()  # naive -> local zone, as the readers do
    rows = []
    for m in PYCAN_MESSAGES:
        if m.is_error_frame:
            rows.append(make_row(start_s + m.timestamp, start_s, m.channel, 0, str(int(m.is_extended_id)), "E",
                                 0, 0, 0, m.is_rx, b""))
        else:
            typ = "R" if m.is_remote_frame else "D"
            payload = bytes(m.dlc) if typ == "R" else bytes(m.data)
            rows.append(make_row(start_s + m.timestamp, start_s, m.channel, m.arbitration_id,
                                 str(int(m.is_extended_id)), typ, m.is_fd, m.bitrate_switch,
                                 m.error_state_indicator, m.is_rx, payload))
    return rows


# ---------------------------------------------------------------------------------------------------
# 2. asammdf 4.20 + compression 2 -> remote master
# ---------------------------------------------------------------------------------------------------

def make_asammdf_420_remote_master(src):
    name = "asammdf_420_remote_master.mf4"
    with MDF(path(src)) as mdf:
        converted = mdf.convert("4.20")
        converted.save(path(name), overwrite=True, compression=2)
        converted.close()
    pin_file_history_time(name)
    return name


# ---------------------------------------------------------------------------------------------------
# 3..5. CAN_DataFrame groups built directly with asammdf
# ---------------------------------------------------------------------------------------------------

def can_dataframe_file(name, start, fields, rows, timestamps, conversions=None):
    """fields: [(short_name, numpy dtype)] in storage order, rows: dicts short_name -> value."""
    dtype = np.dtype([("CAN_DataFrame." + n, t) for n, t in fields])
    arr = np.zeros(len(rows), dtype=dtype)
    for i, r in enumerate(rows):
        for n, _ in fields:
            arr["CAN_DataFrame." + n][i] = r[n]
    mdf = MDF(version="4.10")
    mdf.header.start_time = start
    # a bus source makes asammdf flag the CG BusEvent|PlainBusEvent and the channels BusEvent
    mdf.append(Signal(arr, np.array(timestamps, dtype="<f8"), name="CAN_DataFrame", source=CAN_SOURCE),
               acq_name="CAN", acq_source=CAN_SOURCE)
    for ch in mdf.groups[-1].channels:
        if conversions and ch.name in conversions:
            ch.conversion = conversions[ch.name]
    mdf.save(path(name), overwrite=True, compression=0)
    mdf.close()
    pin_file_history_time(name)
    return name


def data_bytes(payload, width):
    b = bytearray(b"\xEE" * width)  # unused tail must be ignored by readers
    b[:len(payload)] = payload
    return np.frombuffer(bytes(b), dtype="u1")


def make_fd_dlc_table():
    # (t, BusChannel, ID, IDE, DLC code, Dir, EDL, BRS, ESI)
    spec = [
        (0.010001, 1, 0x100, 0, 9, 0, 1, 1, 0),
        (0.020502, 2, 0x18DAF110, 1, 10, 0, 1, 0, 0),
        (0.030003, 1, 0x101, 0, 11, 1, 1, 1, 0),
        (0.040504, 1, 0x102, 0, 12, 0, 1, 0, 0),
        (0.050005, 2, 0x103, 0, 13, 0, 1, 1, 1),
        (0.060506, 1, 0x1FFFFFFF, 1, 14, 0, 1, 1, 0),
        (0.070007, 2, 0x7FF, 0, 15, 0, 1, 1, 0),
        (0.080508, 1, 0x200, 0, 6, 0, 1, 1, 0),   # FD frame carrying only 6 bytes
        (0.090009, 2, 0x300, 0, 8, 0, 0, 0, 0),   # classic CAN frame in the same group
    ]
    fields = [("BusChannel", "u1"), ("ID", "<u4"), ("IDE", "u1"), ("DLC", "u1"), ("DataLength", "u1"),
              ("DataBytes", "(64,)u1"), ("Dir", "u1"), ("EDL", "u1"), ("BRS", "u1"), ("ESI", "u1")]
    rows = []
    for k, (_, bus, cid, ide, dlc, d, edl, brs, esi) in enumerate(spec):
        rows.append(dict(BusChannel=bus, ID=cid, IDE=ide, DLC=dlc, DataLength=dlc,
                         DataBytes=data_bytes(pattern(FD_LEN[dlc], k + 10), 64),
                         Dir=d, EDL=edl, BRS=brs, ESI=esi))
    table = {"default": 0}
    for raw, phys in enumerate(FD_LEN):
        table["raw_%d" % raw] = raw
        table["phys_%d" % raw] = phys
    conv = from_dict(table)
    assert conv.conversion_type == v4c.CONVERSION_TYPE_TAB  # value to value, no interpolation
    name = can_dataframe_file("fd_dlc_table.mf4", FD_TABLE_START, fields, rows, [s[0] for s in spec],
                              {"CAN_DataFrame.DataLength": conv})
    expect = [make_row(FD_TABLE_START.timestamp() + t, FD_TABLE_START.timestamp(), bus, cid, str(ide), "D",
                       edl, brs, esi, d == 0, pattern(FD_LEN[dlc], k + 10))
              for k, (t, bus, cid, ide, dlc, d, edl, brs, esi) in enumerate(spec)]
    return name, expect


def make_ide_before_id():
    spec = [  # (t, BusChannel, IDE, ID, payload, Dir)
        (0.000500, 1, 0, 0x7FF, bytes.fromhex("1122334455667788"), 0),
        (0.001500, 2, 1, 0x1FFFFFFF, bytes.fromhex("AABBCC"), 0),
        (0.002750, 1, 1, 0x123, bytes.fromhex("0102"), 1),   # extended frame with a small ID
        (0.004000, 2, 0, 0x000, b"", 0),
    ]
    fields = [("BusChannel", "u1"), ("IDE", "u1"), ("ID", "<u4"), ("DLC", "u1"), ("DataLength", "u1"),
              ("DataBytes", "(8,)u1"), ("Dir", "u1")]
    rows = [dict(BusChannel=b, IDE=ide, ID=cid, DLC=len(p), DataLength=len(p), DataBytes=data_bytes(p, 8), Dir=d)
            for (_, b, ide, cid, p, d) in spec]
    name = can_dataframe_file("ide_before_id.mf4", IDE_FIRST_START, fields, rows, [s[0] for s in spec])
    s0 = IDE_FIRST_START.timestamp()
    expect = [make_row(s0 + t, s0, b, cid, str(ide), "D", 0, 0, 0, d == 0, p) for (t, b, ide, cid, p, d) in spec]
    return name, expect


def make_no_ide_channel():
    spec = [  # (t, BusChannel, ID, payload)
        (0.100000, 1, 0x123, bytes.fromhex("01")),
        (0.200000, 1, 0x18FEF100, bytes.fromhex("FFEEDDCCBBAA9988")),
        (0.300000, 2, 0x7FF, bytes.fromhex("0A0B")),
        (0.400000, 2, 0x800, bytes.fromhex("0C0D0E")),
    ]
    fields = [("BusChannel", "u1"), ("ID", "<u4"), ("DLC", "u1"), ("DataLength", "u1"),
              ("DataBytes", "(8,)u1"), ("Dir", "u1")]
    rows = [dict(BusChannel=b, ID=cid, DLC=len(p), DataLength=len(p), DataBytes=data_bytes(p, 8), Dir=0)
            for (_, b, cid, p) in spec]
    name = can_dataframe_file("no_ide_channel.mf4", NO_IDE_START, fields, rows, [s[0] for s in spec])
    s0 = NO_IDE_START.timestamp()
    expect = [make_row(s0 + t, s0, b, cid, "?", "D", 0, 0, 0, True, p) for (t, b, cid, p) in spec]
    return name, expect


def make_signals_only():
    name = "signals_only.mf4"
    t = np.array([0.0, 0.5, 1.0, 1.5])
    mdf = MDF(version="4.10")
    mdf.header.start_time = FD_TABLE_START
    mdf.append([Signal(np.array([800.0, 1500.0, 2250.5, 3000.0]), t, name="EngineSpeed", unit="rpm"),
                Signal(np.array([0.0, 12.5, 30.0, 47.25]), t, name="VehicleSpeed", unit="km/h")],
               comment="ordinary signals, no bus logging")
    mdf.append([Signal(np.array([1, 2, 3, 4], dtype="<u2"), t, name="Sensor.ID"),
                Signal(np.array([7, 8, 9, 10], dtype="<u4"), t, name="CAN_DataFrame.IDLE_COUNTER")],
               comment="names that only a substring channel lookup would mistake for CAN bus logging")
    mdf.save(path(name), overwrite=True, compression=0)
    mdf.close()
    pin_file_history_time(name)
    return name


# ---------------------------------------------------------------------------------------------------

NOTES = {
    "pycan_mixed.mf4": [
        "Bus numbering: python-can writes BusChannel 0-based (channel 0 -> 0, channel 1 -> 1), so SavvyCAN must",
        "  keep them as bus 0 and bus 1 (BusChannel is NOT 1-based in this file).",
        "The error frame is stored in the CAN_ErrorFrame group (ID 0, no data). The remote frame has DLC 4 and",
        "  DataLength 0; SavvyCAN represents it as 4 zero bytes.",
    ],
    "asammdf_420_remote_master.mf4": [
        "Same frames and HD start time as pycan_mixed.mf4, converted by asammdf to MDF 4.20 with compression=2:",
        "  each CAN channel group has cg_flags BusEvent|RemoteMaster (0x0A) and takes its time stamps from a",
        "  separate master-only channel group. BusChannel is 0-based exactly as in pycan_mixed.mf4.",
    ],
    "fd_dlc_table.mf4": [
        "Built with asammdf. CAN_DataFrame.DataLength stores the raw DLC code with a value-to-value",
        "  conversion (cc_type 5): 0..8 -> 0..8, 9->12, 10->16, 11->20, 12->24, 13->32, 14->48, 15->64.",
        "  DataBytes is a fixed 64 byte array; bytes past the converted DataLength are 0xEE filler.",
        "  python-can's MF4Reader ignores the conversion and would cut the payloads to 9..15 bytes.",
        "Bus numbering: BusChannel is 1-based (1, 2) -> SavvyCAN bus 0, 1.",
    ],
    "ide_before_id.mf4": [
        "Built with asammdf. Channel order inside CAN_DataFrame: BusChannel, IDE, ID, DLC, DataLength,",
        "  DataBytes(8), Dir. Frame 3 is extended with the small ID 0x123. Unused data bytes are 0xEE filler.",
        "  HD has a +60 min zone offset (TIME_OFFSET_VALID); abs_time itself is UTC.",
        "Bus numbering: BusChannel is 1-based (1, 2) -> SavvyCAN bus 0, 1.",
    ],
    "no_ide_channel.mf4": [
        "Built with asammdf. There is no CAN_DataFrame.IDE channel, so ext is '?' (python-can's MF4Reader",
        "  defaults every such frame to extended). SavvyCAN's rule: ID > 0x7FF -> extended, else standard,",
        "  i.e. 0x123 std, 0x18FEF100 ext, 0x7FF std, 0x800 ext. No EDL/BRS/ESI channels, all Rx.",
        "Bus numbering: BusChannel is 1-based (1, 2) -> SavvyCAN bus 0, 1.",
    ],
}
# columns python-can is known to read differently from the file's real content
PYTHON_CAN_BLIND_SPOTS = {
    "fd_dlc_table.mf4": ("len", "payload"),
    "no_ide_channel.mf4": ("ext",),
}
CAN_FIXTURES = list(NOTES)


def check_committed():
    """Re-read every fixture with the independent readers and compare with the expected files."""
    bad = 0
    for name in CAN_FIXTURES:
        want = read_expected(name)
        local = hd_time_fields(name)[3] & v4c.FLAG_HD_LOCAL_TIME
        # abs times of local-time files depend on the zone of the reading machine
        ignore = ("abs_us_utc",) if local else ()
        for reader, extra in (("asammdf", ()), ("python-can", PYTHON_CAN_BLIND_SPOTS.get(name, ()))):
            try:
                got = read_asammdf(name) if reader == "asammdf" else read_python_can(name)
            except Exception as e:  # e.g. an old python-can without MF4Reader
                # the cross check did not happen, which must not pass for a match
                print("%-32s %-10s could not read: %r" % (name, reader, e))
                bad += 1
                continue
            diffs = differences(want, got, ignore + extra)
            bad += bool(diffs)
            print("%-32s %-10s %s" % (name, reader, "OK" if not diffs else "MISMATCH"))
            for d in diffs:
                print("    " + d)
    print("asammdf", asammdf.__version__, "python-can", can.__version__)
    return bad


def generate():
    # 1
    pycan = make_pycan_mixed()
    assert hd_time_fields(pycan)[3] == v4c.FLAG_HD_LOCAL_TIME
    expect_pycan = pycan_expected_rows()

    # 2
    rm = make_asammdf_420_remote_master(pycan)
    assert hd_time_fields(rm)[3] == v4c.FLAG_HD_LOCAL_TIME
    can_cgs = [c for c in channel_groups(rm) if any(n.startswith("CAN_") for n in c[0])]
    assert len(can_cgs) == 3, can_cgs
    assert all(c[1] & v4c.FLAG_CG_REMOTE_MASTER and c[1] & v4c.FLAG_CG_BUS_EVENT and c[2] for c in can_cgs), can_cgs
    assert all("time" not in c[0] for c in can_cgs), can_cgs

    # 3..5
    fd, expect_fd = make_fd_dlc_table()
    ide, expect_ide = make_ide_before_id()
    names = channel_groups(ide)[0][0]
    assert names[:5] == ["time", "CAN_DataFrame", "CAN_DataFrame.BusChannel", "CAN_DataFrame.IDE",
                         "CAN_DataFrame.ID"], names
    noide, expect_noide = make_no_ide_channel()
    assert not any(n.endswith(".IDE") for n in channel_groups(noide)[0][0])

    # 6
    sig = make_signals_only()
    with MDF(path(sig)) as mdf:
        assert not any(g.channel_group.flags & v4c.FLAG_CG_BUS_EVENT for g in mdf.groups)
    with MF4Reader(path(sig)) as reader:
        assert list(reader) == []

    for name, expect in ((pycan, expect_pycan), (rm, expect_pycan), (fd, expect_fd), (ide, expect_ide),
                         (noide, expect_noide)):
        rows = read_asammdf(name)
        assert not differences(expect, rows), (name, differences(expect, rows))
        pyc = read_python_can(name)
        blind = PYTHON_CAN_BLIND_SPOTS.get(name, ())
        assert not differences(expect, pyc, blind), (name, differences(expect, pyc, blind))
        write_expected(name, rows, NOTES[name])

    for n in sorted(os.listdir(HERE)):
        if n.endswith(".mf4"):
            size = os.path.getsize(path(n))
            assert size < 20 * 1024, (n, size)
            tns, tz, dst, tflags = hd_time_fields(n)
            print("%-32s %6d bytes  HD abs_time_ns=%d tz=%d dst=%d time_flags=%d"
                  % (n, size, tns, tz, dst, tflags))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true", help="only re-read the committed files and compare")
    ap.add_argument("--any-version", action="store_true", help="regenerate even with other library versions")
    args = ap.parse_args()
    if args.check:
        sys.exit(1 if check_committed() else 0)
    found = {"asammdf": asammdf.__version__, "python-can": can.__version__}
    if found != PINNED and not args.any_version:
        sys.exit("expected %s, found %s (use --any-version to go ahead anyway)" % (PINNED, found))
    generate()


if __name__ == "__main__":
    main()
