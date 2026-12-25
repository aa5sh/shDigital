#!/usr/bin/env python3
"""List eQSL inbox cards that have no matching QSO in a QLog ADIF backup.

  python3 scripts/eqsl_missing.py                      # newest IAA*.adi* in Downloads, $QLOG_BACKUP
  python3 scripts/eqsl_missing.py inbox.adi backup.adi -o missing.adi

A card matches a QSO with the same call, band and mode group (phone, CW,
each digital mode) within --minutes (default 30). Only cards with nothing
like them in the log go in the output file. Near-misses (same call but another
band, mode or time, or a call one character off) are printed beside the closest
QSO for you to judge; --include-near exports them too. Cards from shortwave
listeners are not QSOs, so they are only counted (--show-swl lists them).
The input files are only read. Standard library only.
"""
import argparse
import os
import re
import sys
from collections import defaultdict
from datetime import datetime, timedelta, timezone
from pathlib import Path

DOWNLOADS = Path.home() / "Downloads"
BACKUP = os.environ.get("QLOG_BACKUP")
TAG = re.compile(rb"<([A-Za-z0-9_]+)(?::(\d+)(?::[^>]*)?)?>")
PHONE = {"SSB", "USB", "LSB", "AM", "FM", "PHONE", "DIGITALVOICE", "DV", "DSTAR", "C4FM", "DMR"}
GENERIC_DATA = {"DATA", "DIGITAL", "MFSK"}


def text(raw):
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        return raw.decode("latin-1")


def read_adif(path):
    """Return (records, count of records without a usable call/date/time)."""
    data = Path(path).read_bytes()
    header = re.search(rb"<eoh>", data, re.I)
    pos = header.end() if header else 0
    records, record, bad = [], {}, 0
    while match := TAG.search(data, pos):
        name, pos = match[1].decode().upper(), match.end()
        if name == "EOR":
            if prepare(record):
                records.append(record)
            elif record:
                bad += 1
            record = {}
        elif match[2]:
            end = pos + int(match[2])
            record[name] = text(data[pos:end]).strip()
            pos = end
    return records, bad


def mode_group(record):
    mode, sub = record.get("MODE", "").upper(), record.get("SUBMODE", "").upper()
    if mode in PHONE:
        return "PHONE"
    if sub and mode in ("MFSK", "PSK", "DATA", "DIGITAL"):
        mode = sub
    return "PSK31" if mode == "BPSK31" else mode


def prepare(record):
    stamp = record.get("QSO_DATE", "") + record.get("TIME_ON", "").ljust(6, "0")[:6]
    try:
        record["_time"] = datetime.strptime(stamp, "%Y%m%d%H%M%S")
    except ValueError:
        return False
    record["_call"] = record.get("CALL", "").upper()
    record["_band"] = record.get("BAND", "").lower()
    record["_mode"] = mode_group(record)
    return bool(record["_call"])


def base_call(call):
    """Longest part containing a digit: W1ABC for W1ABC/4 or VP9/W1ABC."""
    parts = [p for p in call.split("/") if re.search(r"\d", p)]
    return max(parts, key=len) if parts else call


def same_mode(a, b):
    digital = lambda mode: mode not in ("PHONE", "CW", "")
    return a == b or (digital(a) and digital(b) and (a in GENERIC_DATA or b in GENERIC_DATA))


def one_off(a, b):
    """True when one character is changed, added or dropped."""
    if a == b or abs(len(a) - len(b)) > 1:
        return False
    if len(a) > len(b):
        a, b = b, a
    i = next((k for k, (x, y) in enumerate(zip(a, b)) if x != y), len(a))
    return a[i + 1:] == b[i + 1:] if len(a) == len(b) else a[i:] == b[i + 1:]


def gap(a, b):
    return abs(a["_time"] - b["_time"])


def near_miss(card, by_call, by_day, window):
    """(category, closest QSO) explaining why a card did not match."""
    same = by_call.get(base_call(card["_call"]), [])
    # Another band or mode minutes later is usually a second QSO, so keep this tight.
    for q in sorted((q for q in same if gap(card, q) <= min(window, timedelta(minutes=15))),
                    key=lambda q: gap(card, q)):
        wrong = [n for n, ok in (("band", q["_band"] == card["_band"]),
                                 ("mode", same_mode(q["_mode"], card["_mode"]))) if not ok]
        return "different " + " and ".join(wrong), q
    alike = [q for q in same if q["_band"] == card["_band"] and same_mode(q["_mode"], card["_mode"])]
    closest = min(alike, key=lambda q: gap(card, q), default=None)
    if closest and gap(card, closest) <= timedelta(hours=26):
        return "different time", closest
    day = card["_time"].date()
    for d in (day - timedelta(days=1), day, day + timedelta(days=1)):
        for q in by_day.get(d, []):
            if (gap(card, q) <= timedelta(minutes=5) and q["_band"] == card["_band"]
                    and same_mode(q["_mode"], card["_mode"]) and one_off(card["_call"], q["_call"])):
                return "similar call", q
    return "not in log", None


def compare(cards, log, minutes):
    window = timedelta(minutes=minutes)
    by_call, by_day = defaultdict(list), defaultdict(list)
    for q in log:
        by_call[base_call(q["_call"])].append(q)
        by_day[q["_time"].date()].append(q)
    missing, seen, matched, repeats = [], set(), 0, 0
    for card in cards:
        if any(q["_band"] == card["_band"] and same_mode(q["_mode"], card["_mode"])
               and gap(card, q) <= window for q in by_call.get(base_call(card["_call"]), [])):
            matched += 1
            continue
        key = (card["_call"], card["_time"], card["_band"], card["_mode"])
        if key in seen:
            repeats += 1
            continue
        seen.add(key)
        missing.append((card, *near_miss(card, by_call, by_day, window)))
    missing.sort(key=lambda m: m[0]["_time"])
    return missing, matched, repeats


def field(name, value):
    return f"<{name}:{len(value.encode('utf-8'))}>{value}" if value else ""


def adif_record(card, station):
    # In the inbox RST_SENT is what the other station sent, i.e. our RST_RCVD.
    values = [("CALL", card["_call"]), ("QSO_DATE", card["QSO_DATE"]),
              ("TIME_ON", card["_time"].strftime("%H%M%S")), ("BAND", card["_band"]),
              ("MODE", card.get("MODE", "")), ("SUBMODE", card.get("SUBMODE", "")),
              ("PROP_MODE", card.get("PROP_MODE", "")), ("SAT_NAME", card.get("SAT_NAME", "")),
              ("RST_RCVD", card.get("RST_SENT", "")), ("GRIDSQUARE", card.get("GRIDSQUARE", "").upper()),
              ("STATION_CALLSIGN", station), ("OPERATOR", station),
              ("EQSL_QSL_RCVD", card.get("EQSL_QSL_RCVD", "")), ("EQSL_QSLRDATE", card.get("EQSL_QSLRDATE", ""))]
    return "".join(field(n, v) for n, v in values) + "<EOR>\n"


def describe(r):
    mode = r.get("SUBMODE") if r.get("MODE", "").upper() == "MFSK" else ""
    return f"{r['_call']:<11} {r['_time']:%Y-%m-%d %H:%M}  {r['_band']:<5} {mode or r.get('MODE', ''):<6}"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("inbox", nargs="?", type=Path, help="eQSL inbox ADIF (default: newest IAA*.adi* in Downloads)")
    parser.add_argument("backup", nargs="?", type=Path, default=BACKUP, help="QLog ADIF export (default: $QLOG_BACKUP)")
    parser.add_argument("-o", "--output", type=Path, help="default: eQSL_missing_<date>.adi in Downloads")
    parser.add_argument("--minutes", type=int, default=30, help="allowed time difference (default 30)")
    parser.add_argument("--since", metavar="YYYYMMDD", default="", help="only cards for QSOs on or after this date")
    parser.add_argument("--include-near", action="store_true", help="also write near-misses to the ADIF file")
    parser.add_argument("--show-swl", action="store_true", help="list the listener cards")
    parser.add_argument("--station", default="AA5SH", help="your call in the output (default AA5SH)")
    args = parser.parse_args()
    inbox = args.inbox or max(DOWNLOADS.glob("IAA*.adi*"), key=lambda p: p.stat().st_mtime, default=None)
    if not inbox:
        sys.exit("No eQSL inbox file (IAA*.adi*) in Downloads; give its path.")
    if not args.backup:
        sys.exit("No QLog backup given; pass its path or set QLOG_BACKUP.")
    for path in (inbox, args.backup):
        if not path.is_file():
            sys.exit(f"File not found: {path}")
    output = args.output or DOWNLOADS / f"eQSL_missing_{datetime.now():%Y-%m-%d}.adi"
    if output.resolve() in (inbox.resolve(), args.backup.resolve()):
        sys.exit("The output would overwrite an input file.")

    cards, bad_cards = read_adif(inbox)
    log, bad_log = read_adif(args.backup)
    if not cards or not log:
        sys.exit(f"No QSOs found in {inbox if not cards else args.backup}")
    cards = [c for c in cards if c["QSO_DATE"] >= args.since]
    swl = [c for c in cards if c.get("APP_EQSL_SWL", "").upper() == "Y"]
    cards = [c for c in cards if c.get("APP_EQSL_SWL", "").upper() != "Y"]
    missing, matched, repeats = compare(cards, log, args.minutes)

    print(f"eQSL inbox: {inbox.name}, {len(cards)} QSO cards + {len(swl)} listener (SWL) cards\nBackup:     {args.backup.name}, {len(log)} QSOs")
    if bad_cards or bad_log:
        print(f"Skipped without a valid call/date/time: {bad_cards} cards, {bad_log} QSOs")
    absent = sum(m[1] == "not in log" for m in missing)
    print(f"Matched {matched}, not in log {absent}, near-misses {len(missing) - absent}" + (f", repeated cards ignored {repeats}" if repeats else ""))
    groups = defaultdict(list)
    for item in missing:
        groups[item[1]].append(item)
    for name in sorted(groups, key=lambda n: (n != "not in log", n)):
        print(f"\n{name.upper()} ({len(groups[name])})")
        for card, _, q in groups[name]:
            print("  " + describe(card) + (f"  | log: {describe(q)}" if q else ""))

    if args.show_swl:
        print(f"\nLISTENER CARDS ({len(swl)})")
        for card in swl:
            print("  " + describe(card))

    export = [m[0] for m in missing if args.include_near or m[1] == "not in log"]
    with open(output, "w", encoding="utf-8") as f:
        f.write(f"eQSL cards missing from {args.backup.name} - generated {datetime.now(timezone.utc):%Y-%m-%d %H:%M} UTC\n"
                "<ADIF_VER:5>3.1.6\n<PROGRAMID:12>eqsl_missing\n<EOH>\n")
        f.writelines(adif_record(card, args.station) for card in export)
    print(f"\nWrote {len(export)} records to {output}")


if __name__ == "__main__":
    main()
