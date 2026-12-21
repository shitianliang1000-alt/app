#!/usr/bin/env python3
"""GTFS（GTFS-JP）の zip を、アプリが読む小さな「時刻の束」にする。

  python3 app-c/tools/gtfs_pack.py feed.zip --name "京都市バス" --agency "京都市交通局" \
      --license "CC BY 4.0" --url "https://..." -o app-c/assets/gtfs/kyoto-citybus.tsv

収録した見どころと玄関口の駅（src/data_gen.c の緯度・経度）から 600m 以内の乗り場と、
その乗り場を2か所以上通る便だけを残します。外の部品は使いません（標準ライブラリだけ）。

束の形（UTF-8、タブ区切り、# で始まる行は読まない。番号はその束の中で 0 から）:
  F  名前  事業者  許諾  出典URL         ← 束のはじまり
  S  乗り場の名前  緯度  経度
  R  系統の短い名前  長い名前
  H  行き先
  C  月火水木金土日の 1/0（7文字）  開始日  終了日  走る日（,区切り）  走らない日（,区切り）
  T  系統  運行日  行き先（無ければ空）  乗り場,0時からの分;乗り場,分;…
"""
import argparse
import csv
import io
import math
import os
import re
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
NEAR_M = 600.0


def read_points(path):
    """data_gen.c の「35.00370f,135.77190f」の組を全部拾う"""
    pts = []
    with open(path, encoding="utf-8") as f:
        for m in re.finditer(r"(-?\d{1,2}\.\d+)f,\s*(-?\d{2,3}\.\d+)f", f.read()):
            lat, lng = float(m.group(1)), float(m.group(2))
            if 20 < lat < 50 and 120 < lng < 155:
                pts.append((lat, lng))
    return pts


def meters(a, b):
    k = math.pi / 180
    x = (b[1] - a[1]) * k * math.cos((a[0] + b[0]) * 0.5 * k)
    y = (b[0] - a[0]) * k
    return math.hypot(x, y) * 6371000.0


class Grid:
    def __init__(self, pts, cell=0.01):
        self.cell, self.cells = cell, {}
        for p in pts:
            self.cells.setdefault(self.key(p), []).append(p)

    def key(self, p):
        return (int(math.floor(p[0] / self.cell)), int(math.floor(p[1] / self.cell)))

    def near(self, p, r=NEAR_M):
        ky, kx = self.key(p)
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for q in self.cells.get((ky + dy, kx + dx), ()):
                    if meters(p, q) <= r:
                        return True
        return False


def table(z, name):
    names = {os.path.basename(n): n for n in z.namelist()}
    if name not in names:
        return []
    data = z.read(names[name]).decode("utf-8-sig", errors="replace")
    return list(csv.DictReader(io.StringIO(data)))


def minutes(t):
    t = (t or "").strip()
    if not t:
        return None
    h, m = t.split(":")[:2]
    return int(h) * 60 + int(m)


def clean(s):
    return re.sub(r"[\t\r\n]+", " ", (s or "").strip())


def pack(zpath, args, grid, out):
    z = zipfile.ZipFile(zpath)
    stops = table(z, "stops.txt")
    keep = {}
    stop_rows = []
    for s in stops:
        if s.get("location_type", "0") not in ("", "0"):
            continue
        try:
            p = (float(s["stop_lat"]), float(s["stop_lon"]))
        except (KeyError, ValueError):
            continue
        if grid.near(p):
            keep[s["stop_id"]] = len(stop_rows)
            stop_rows.append((clean(s.get("stop_name")), p))
    if not keep:
        print("見どころの近くに乗り場がありません", file=sys.stderr)
        return 0

    by_trip = {}
    for st in table(z, "stop_times.txt"):
        sid = st.get("stop_id")
        if sid not in keep:
            continue
        mn = minutes(st.get("departure_time")) or minutes(st.get("arrival_time"))
        if mn is None:
            continue
        by_trip.setdefault(st["trip_id"], []).append((int(st.get("stop_sequence") or 0), keep[sid], mn))

    trips = [t for t in table(z, "trips.txt") if len(by_trip.get(t["trip_id"], ())) >= 2]
    routes = {r["route_id"]: r for r in table(z, "routes.txt")}
    route_ix, service_ix, head_ix = {}, {}, {}
    route_rows, head_rows = [], []
    for t in trips:
        rid = t["route_id"]
        if rid not in route_ix:
            r = routes.get(rid, {})
            route_ix[rid] = len(route_rows)
            route_rows.append((clean(r.get("route_short_name")), clean(r.get("route_long_name"))))
        h = clean(t.get("trip_headsign"))
        if h and h not in head_ix:
            head_ix[h] = len(head_rows)
            head_rows.append(h)
        service_ix.setdefault(t["service_id"], len(service_ix))

    cal = {c["service_id"]: c for c in table(z, "calendar.txt")}
    add, rem = {}, {}
    for c in table(z, "calendar_dates.txt"):
        (add if c.get("exception_type") == "1" else rem).setdefault(c["service_id"], []).append(c["date"])
    days = ("monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday")

    w = out.write
    w(f"F\t{clean(args.name)}\t{clean(args.agency)}\t{clean(args.license)}\t{clean(args.url)}\n")
    for name, (lat, lng) in stop_rows:
        w(f"S\t{name}\t{lat:.6f}\t{lng:.6f}\n")
    for short, long in route_rows:
        w(f"R\t{short}\t{long}\n")
    for h in head_rows:
        w(f"H\t{h}\n")
    for sid in sorted(service_ix, key=service_ix.get):
        c = cal.get(sid)
        mask = "".join(c.get(d, "0") for d in days) if c else "0000000"
        start = c.get("start_date", "0") if c else "0"
        end = c.get("end_date", "0") if c else "0"
        w(f"C\t{mask}\t{start}\t{end}\t{','.join(add.get(sid, []))}\t{','.join(rem.get(sid, []))}\n")
    n = 0
    for t in trips:
        seq = sorted(by_trip[t["trip_id"]])
        body = ";".join(f"{s},{m}" for _, s, m in seq)
        h = clean(t.get("trip_headsign"))
        w(f"T\t{route_ix[t['route_id']]}\t{service_ix[t['service_id']]}\t{head_ix[h] if h else ''}\t{body}\n")
        n += 1
    print(f"{os.path.basename(zpath)}: 乗り場 {len(stop_rows)}・系統 {len(route_rows)}・便 {n}", file=sys.stderr)
    return n


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("zip")
    ap.add_argument("--name", required=True)
    ap.add_argument("--agency", required=True)
    ap.add_argument("--license", required=True)
    ap.add_argument("--url", required=True)
    ap.add_argument("--points", default=os.path.join(HERE, "..", "src", "data_gen.c"))
    ap.add_argument("-o", "--out", required=True)
    args = ap.parse_args()
    grid = Grid(read_points(args.points))
    with open(args.out, "w", encoding="utf-8", newline="\n") as out:
        out.write(f"# {os.path.basename(args.zip)} を tools/gtfs_pack.py でまとめたもの\n")
        n = pack(args.zip, args, grid, out)
    if not n:
        os.remove(args.out)
        sys.exit(1)
    # アプリはこの一覧に並んだ束を読む
    lst = os.path.join(os.path.dirname(os.path.abspath(args.out)), "feeds.txt")
    names = []
    if os.path.exists(lst):
        with open(lst, encoding="utf-8") as f:
            names = [l.strip() for l in f if l.strip()]
    base = os.path.basename(args.out)
    if base not in names:
        names.append(base)
        with open(lst, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(names) + "\n")


if __name__ == "__main__":
    main()
