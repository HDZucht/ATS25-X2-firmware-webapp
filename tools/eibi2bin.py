#!/usr/bin/env python3
"""EiBi-Sendeplan (sked-XNN.csv von eibispace.de) → eibi.bin für die ATS25-Hausfirmware.

Format (little endian), gelesen von Haus.ino:
  Kopf 16 Byte: b"EIBI" · uint32 Anzahl · 8 Byte Saison (z. B. b"B26")
  je Eintrag 48 Byte, sortiert nach kHz, dann Beginn:
    uint16 kHz · uint16 Beginn (Minuten UTC) · uint16 Ende (Minuten UTC, 1440 = 24:00)
    uint8 Tage (Bit0 = Mo … Bit6 = So, 0 = täglich) · uint8 Flags (Bit0 = unregelmäßig)
    char[28] Sender · char[4] Sprache · char[4] Zielgebiet · char[4] ITU-Land

Aufruf:
  eibi2bin.py                      # aktuelle Saison laden, eibi.bin schreiben
  eibi2bin.py --csv sked-b26.csv   # vorhandene Datei umwandeln
  eibi2bin.py --hochladen ats25.local   # zusätzlich per WLAN aufs Radio

Saison: A = letzter Sonntag im März bis letzter Sonntag im Oktober, sonst B
(B26 läuft von Ende Oktober 2026 bis Ende März 2027).
"""
import argparse, datetime as dt, re, struct, sys, unicodedata, urllib.request

DAYS = ["Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"]
DAY_RE = re.compile(r"(Mo|Tu|We|Th|Fr|Sa|Su)(?:-(Mo|Tu|We|Th|Fr|Sa|Su))?")
REC = struct.Struct("<HHHBB28s4s4s4s")
assert REC.size == 48


def last_sunday(year, month):
    d = dt.date(year, month + 1, 1) - dt.timedelta(days=1)
    return d - dt.timedelta(days=(d.weekday() - 6) % 7)


def current_season(today=None):
    t = today or dt.date.today()
    a_start, a_end = last_sunday(t.year, 3), last_sunday(t.year, 10)
    if a_start <= t < a_end:
        return f"a{t.year % 100:02d}"
    return f"b{(t.year if t >= a_end else t.year - 1) % 100:02d}"


def ascii(s, n):
    s = unicodedata.normalize("NFKD", s).encode("ascii", "ignore").decode()
    return s.strip()[:n].encode("ascii")


def parse_days(s):
    """→ (Bitmaske, unregelmäßig). Leeres Feld = täglich."""
    s = s.strip()
    if not s:
        return 0, False
    if re.fullmatch(r"[1-7]+", s):                       # 157 = Mo, Fr, So
        return sum(1 << (int(c) - 1) for c in set(s)), False
    mask = 0
    for a, b in DAY_RE.findall(s):
        i = DAYS.index(a)
        j = DAYS.index(b) if b else i
        while True:
            mask |= 1 << i
            if i == j:
                break
            i = (i + 1) % 7                               # We-Mo läuft über das Wochenende
    irregular = bool(re.search(r"irr|alt|\d\.|\d+[A-Z][a-z]{2}", s)) or not mask
    return mask, irregular


def hhmm(s):
    return int(s[:2]) * 60 + int(s[2:])


def convert(text):
    rows = []
    for line in text.splitlines()[1:]:
        f = line.split(";")
        if len(f) < 9:
            continue
        try:
            khz = round(float(f[0]))
        except ValueError:
            continue
        if not 150 <= khz <= 30000:
            continue
        m = re.fullmatch(r"(\d{4})-(\d{4})", f[1].strip())
        if not m:
            continue
        start, stop = hhmm(m[1]), hhmm(m[2])
        days, irr = parse_days(f[2])
        rows.append((khz, start, stop, days, 1 if irr else 0,
                     ascii(f[4], 28), ascii(f[5], 4), ascii(f[6], 4), ascii(f[3], 4)))
    rows.sort(key=lambda r: (r[0], r[1]))
    return rows


def pack(rows, season):
    head = b"EIBI" + struct.pack("<I", len(rows)) + season.upper().encode()[:8].ljust(8, b"\0")
    return head + b"".join(REC.pack(*r) for r in rows)


def upload(host, data):
    boundary = "----ats25eibi"
    body = (f"--{boundary}\r\nContent-Disposition: form-data; name=\"f\"; filename=\"eibi.bin\"\r\n"
            "Content-Type: application/octet-stream\r\n\r\n").encode() + data + f"\r\n--{boundary}--\r\n".encode()
    req = urllib.request.Request(f"http://{host}/eibi", data=body, method="POST",
                                 headers={"Content-Type": f"multipart/form-data; boundary={boundary}"})
    urllib.request.urlopen(req, timeout=120).read()
    status = urllib.request.urlopen(f"http://{host}/api/status", timeout=10).read().decode()
    print("Radio meldet:", status)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--csv", help="vorhandene sked-XNN.csv statt Download")
    ap.add_argument("--saison", help="z. B. b26; Standard: aktuelle Saison")
    ap.add_argument("-o", "--out", default="eibi.bin")
    ap.add_argument("--hochladen", metavar="HOST", help="z. B. ats25.local")
    a = ap.parse_args()
    season = (a.saison or current_season()).lower()
    if a.csv:
        raw = open(a.csv, "rb").read()
        m = re.search(r"sked-([ab]\d\d)", a.csv)
        if m and not a.saison:
            season = m[1]
    else:
        url = f"http://www.eibispace.de/dx/sked-{season}.csv"
        print("lade", url)
        raw = urllib.request.urlopen(url, timeout=60).read()
    rows = convert(raw.decode("latin-1"))
    data = pack(rows, season)
    open(a.out, "wb").write(data)
    print(f"{a.out}: Saison {season.upper()}, {len(rows)} Einträge, {len(data)} Byte")
    if a.hochladen:
        upload(a.hochladen, data)


if __name__ == "__main__":
    sys.exit(main())
