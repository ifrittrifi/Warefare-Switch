#!/usr/bin/env python3
"""Susun MW3-data*.zip (tools/kemas_data.py) ke folder files simulasi: file berlubang + catatan bagian yang ada (.ada).
  susun_data.py <folder files> <zip> [zip ...]"""
import os, sys, zipfile
akar = sys.argv[1]
for n in sys.argv[2:]:
    with zipfile.ZipFile(n) as z:
        for i in z.infolist():
            path, a, besar = i.filename.rsplit("@", 2); a, besar = int(a), int(besar)
            p = os.path.normpath(os.path.join(akar, path.lower()))
            if not p.startswith(os.path.normpath(akar) + os.sep): sys.exit("nama tidak wajar: " + path)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            d = z.read(i)
            ada = []
            if os.path.exists(p + ".ada"): ada = [tuple(map(int, l.split())) for l in open(p + ".ada")]
            elif os.path.exists(p): os.remove(p)       # tiruan
            with open(p, "r+b" if os.path.exists(p) else "w+b") as f: f.truncate(besar); f.seek(a); f.write(d)
            gab = []
            for x, y in sorted(ada + [(a, a + len(d))]):
                if gab and x <= gab[-1][1]: gab[-1] = (gab[-1][0], max(y, gab[-1][1]))
                else: gab.append((x, y))
            open(p + ".ada", "w").writelines(f"{x} {y}\n" for x, y in gab)
    print(os.path.basename(n), "ok")
