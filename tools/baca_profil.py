#!/usr/bin/env python3
"""Ringkas profil simulasi: baca_profil.py <sim> <profil.txt> [simbol.txt] [jumlah baris]"""
import bisect, subprocess, sys
from collections import Counter
sim, prof = sys.argv[1:3]; sdk = {}
if len(sys.argv) > 3:
    for l in open(sys.argv[3]):
        c = l.split(); sdk.setdefault("func_" + c[0], c[3])
top = int(sys.argv[4]) if len(sys.argv) > 4 else 25
s = sorted((int(a, 16), n) for a, t, n in (l.split(None, 2) for l in subprocess.run(["nm", "-C", "--defined-only", sim], capture_output=True, text=True).stdout.splitlines()) if t in "tTwW")
k = [a for a, _ in s]; total, per = Counter(), {}
for l in open(prof):
    n, tid, a, *luar = l.split(None, 3); a = int(a, 16); i = bisect.bisect_right(k, a) - 1
    nama = s[i][1].strip() if 0 <= i and a < k[-1] + 0x1000 else "(pustaka) " + luar[0].strip() if luar else "(kernel)"
    if nama in sdk: nama += " " + sdk[nama]
    total[tid] += int(n); per.setdefault(tid, Counter())[nama] += int(n)
for tid, n in total.most_common(4):
    print(f"== thread {tid}: {n} ms CPU")
    for f, m in per[tid].most_common(top): print(f"  {100*m/n:5.1f}%  {f[:100]}")
