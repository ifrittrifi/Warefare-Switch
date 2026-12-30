#!/usr/bin/env python3
"""Terjemahkan main.dol ke C++ untuk simulasi PC tanpa .NET (NRO tetap memakai WiiCompiled).
  terjemah_sim.py <main.dol yang sudah digabung modulnya (tools/rel.py)> <peta.txt> <hooks.inc> <folder_keluar>
Tiap fungsi menjadi func_XXXXXXXX(CpuContext*), sama seperti keluaran WiiCompiled, jadi runtime dan hook-nya sama."""
import bisect, os, re, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
u32 = lambda b, o: struct.unpack_from(">I", b, o)[0]
PENJADWAL = 0x800B5F10          # SelectThread: bacaannya harus lewat jalur lambat agar idle terdeteksi


def main(p_dol, p_peta, p_hook, keluar):
    d = open(p_dol, "rb").read()
    w, data, akhir = {}, {}, []
    for i in range(18):
        o, a, z = u32(d, i*4), u32(d, 0x48+i*4), u32(d, 0x90+i*4)
        if not z: continue
        (w if i < 7 else data).update(zip(range(a, a + z//4*4, 4), struct.unpack_from(">%dI" % (z//4), d, o)))
        if i < 7: akhir.append(a + z//4*4)
    s16 = lambda x: (x & 0xFFFF ^ 0x8000) - 0x8000

    def cabang(x, a):
        op = x >> 26
        if op == 18: t = x & 0x3FFFFFC; t -= (t & 0x2000000) << 1
        elif op == 16: t = x & 0xFFFC; t -= (t & 0x8000) << 1
        else: return None
        return (t if x & 2 else a + t) & 0xFFFFFFFF

    def tabel(a, awal):
        hi, hasil = {}, set()
        for p in range(awal, a, 4):
            x = w[p]; op, r, s = x >> 26, x >> 21 & 31, x >> 16 & 31
            if op == 15 and s == 0: hi[r] = (x & 0xFFFF) << 16
            elif op in (14, 32) and s in hi:
                b = (hi[s] + s16(x)) & 0xFFFFFFFF; t = []
                while b in data and data[b] in w and awal <= data[b] < awal + 0x20000: t.append(data[b]); b += 4
                if len(t) >= 2: hasil.update(t)
        return hasil

    mulai = {int(l.split()[0], 16) for l in open(p_peta)}
    mulai |= {t for a, x in w.items() if x >> 26 in (16, 18) and x & 1 for t in [cabang(x, a)] if t in w}
    # cabang ke tengah fungsi lain: tujuannya dijadikan awal fungsi juga
    while True:
        urut = sorted(mulai | {min(a for a in w)}); baru = set()
        for i, a in enumerate(urut):
            e = urut[i+1] if i + 1 < len(urut) else max(akhir)
            for p in range(a, e, 4):
                x = w.get(p)
                if x is None: break
                t = cabang(x, p)
                if t is not None and t in w and not a <= t < e and t not in mulai: baru.add(t)
        if not baru: break
        mulai |= baru
    urut = sorted(mulai)
    print(len(urut), "fungsi")

    def syarat(bo, bi):
        k = []
        if not bo & 4: k.append(("(--c->ctr == 0)" if bo & 2 else "(--c->ctr != 0)"))
        if not bo & 16: k.append(f"crb(c,{bi})" if bo & 8 else f"!crb(c,{bi})")
        return " && ".join(k) or "1"

    def satu(x, a):
        """satu instruksi bukan lompatan -> C++, atau None bila tidak dikenal"""
        op, D, A, B, Cc = x >> 26, x >> 21 & 31, x >> 16 & 31, x >> 11 & 31, x >> 6 & 31
        i, ui, r = s16(x), x & 0xFFFF, x & 1
        a0 = f"G({A})" if A else "0u"; ea = f"{a0}+({i})"; ex = f"{a0}+G({B})"
        RC = lambda n: f" rc(c,G({n}));" if r else ""
        if op == 7: return f"G({D})=G({A})*(u32)({i});"
        if op == 8: return f"G({D})=add3(c,~G({A}),(u32)({i}),1);"
        if op == 10: return f"cmpU(c,{D>>2},G({A}),{ui}u);"
        if op == 11: return f"cmpS(c,{D>>2},(s32)G({A}),{i});"
        if op in (12, 13): return f"G({D})=add3(c,G({A}),(u32)({i}),0);" + (f" rc(c,G({D}));" if op == 13 else "")
        if op == 14: return f"G({D})={ea};"
        if op == 15: return f"G({D})={a0}+{ui << 16 & 0xFFFFFFFF:#x}u;"
        if op in (20, 21, 23):
            mb, me = Cc, x >> 1 & 31
            m = ((0xFFFFFFFF >> mb) & (0xFFFFFFFF << (31-me)) if mb <= me else (0xFFFFFFFF >> mb) | (0xFFFFFFFF << (31-me))) & 0xFFFFFFFF
            v = f"rol(G({D}),{B if op != 23 else f'G({B})'})"
            if op == 20: return f"G({A})=(G({A})&{~m & 0xFFFFFFFF:#x}u)|({v}&{m:#x}u);" + RC(A)
            return f"G({A})={v}&{m:#x}u;" + RC(A)
        if op in (24, 25, 26, 27, 28, 29):
            v = ui << 16 if op & 1 else ui; o = {12: "|", 13: "^", 14: "&"}[op >> 1]
            return f"G({A})=G({D}){o}{v:#x}u;" + (f" rc(c,G({A}));" if op >= 28 else "")
        L = {32: "L32({})", 34: "L8({})", 40: "L16({})", 42: "(u32)(s32)(int16_t)L16({})"}
        S = {36: "S32", 38: "S8", 44: "S16"}
        if 32 <= op < 46:
            up = op & 1; b = op & ~1; e = f"G({A})+({i})" if up else ea
            if b in L: return f"{{u32 e={e}; G({D})={L[b].format('e')};" + (f" G({A})=e;" if up else "") + "}"
            return f"{{u32 e={e}; {S[b]}(e,G({D}));" + (f" G({A})=e;" if up else "") + "}"
        if op == 46: return f"{{u32 e={ea}; " + " ".join(f"G({q})=L32(e+{(q-D)*4});" for q in range(D, 32) if q != A or q == 31) + "}"
        if op == 47: return f"{{u32 e={ea}; " + " ".join(f"S32(e+{(q-D)*4},G({q}));" for q in range(D, 32)) + "}"
        if 48 <= op < 56:
            up = op & 1; b = op & ~1; e = f"G({A})+({i})" if up else ea
            s = {48: f"F0({D})=F1({D})=sf(L32(e));", 50: f"FR({D})=L64(e);", 52: f"S32(e,fs(F0({D})));", 54: f"S64(e,FR({D}));"}[b]
            return f"{{u32 e={e}; {s}" + (f" G({A})=e;" if up else "") + "}"
        if op in (56, 57, 60, 61):
            q = x & 0xFFF; q = (q ^ 0x800) - 0x800; W, I = x >> 15 & 1, x >> 12 & 7
            e = f"G({A})+({q})" if op & 1 else f"{a0}+({q})"
            return f"{{u32 e={e}; {'psql' if op < 60 else 'psqst'}(c,{D},e,{W},{I});" + (f" G({A})=e;" if op & 1 else "") + "}"
        if op == 31:
            k = x >> 1 & 0x3FF; oe = k >> 9; k9 = k & 0x1FF
            ar = {266: f"G({A})+G({B})", 40: f"G({B})-G({A})", 235: f"G({A})*G({B})", 104: f"0u-G({A})",
                  10: f"add3(c,G({A}),G({B}),0)", 8: f"add3(c,~G({A}),G({B}),1)", 138: f"add3(c,G({A}),G({B}),ca(c))",
                  136: f"add3(c,~G({A}),G({B}),ca(c))", 202: f"add3(c,G({A}),0,ca(c))", 200: f"add3(c,~G({A}),0,ca(c))",
                  234: f"add3(c,G({A}),~0u,ca(c))", 232: f"add3(c,~G({A}),~0u,ca(c))",
                  491: f"divw(G({A}),G({B}))", 459: f"(G({B})?G({A})/G({B}):0u)",
                  75: f"(u32)(((s64)(s32)G({A})*(s32)G({B}))>>32)", 11: f"(u32)(((u64)G({A})*G({B}))>>32)"}
            if k in ar or (oe and k9 in ar): return f"G({D})={ar[k if k in ar else k9]};" + RC(D)
            lo = {28: f"G({D})&G({B})", 60: f"G({D})&~G({B})", 444: f"G({D})|G({B})", 412: f"G({D})|~G({B})", 316: f"G({D})^G({B})",
                  124: f"~(G({D})|G({B}))", 476: f"~(G({D})&G({B}))", 284: f"~(G({D})^G({B}))",
                  24: f"(G({B})&32?0u:G({D})<<(G({B})&31))", 536: f"(G({B})&32?0u:G({D})>>(G({B})&31))",
                  792: f"sraw(c,G({D}),G({B}))", 824: f"sraw(c,G({D}),{B})", 922: f"(u32)(s32)(int16_t)G({D})", 954: f"(u32)(s32)(int8_t)G({D})", 26: f"clz(G({D}))"}
            if k in lo: return f"G({A})={lo[k]};" + RC(A)
            if k == 0: return f"cmpS(c,{D>>2},(s32)G({A}),(s32)G({B}));"
            if k == 32: return f"cmpU(c,{D>>2},G({A}),G({B}));"
            m = {23: "L32({})", 87: "L8({})", 279: "L16({})", 343: "(u32)(s32)(int16_t)L16({})", 534: "__builtin_bswap32(L32({}))", 790: "(u32)__builtin_bswap16(L16({}))", 20: "L32({})"}
            if k in m: return f"G({D})={m[k].format(ex)};"
            if k - 32 in m: return f"{{u32 e=G({A})+G({B}); G({D})={m[k-32].format('e')}; G({A})=e;}}"
            m = {151: "S32", 215: "S8", 407: "S16"}
            if k in m: return f"{m[k]}({ex},G({D}));"
            if k - 32 in m: return f"{{u32 e=G({A})+G({B}); {m[k-32]}(e,G({D})); G({A})=e;}}"
            if k == 662: return f"S32({ex},__builtin_bswap32(G({D})));"
            if k == 918: return f"S16({ex},__builtin_bswap16((u16)G({D})));"
            if k == 150: return f"S32({ex},G({D})); crs(c,0,2);"
            f = {535: f"F0({D})=F1({D})=sf(L32(e));", 599: f"FR({D})=L64(e);", 663: f"S32(e,fs(F0({D})));", 727: f"S64(e,FR({D}));", 983: f"S32(e,(u32)FR({D}));"}
            if k in f: return f"{{u32 e={ex}; {f[k]}}}"
            if k != 983 and k - 32 in f: return f"{{u32 e=G({A})+G({B}); {f[k-32]} G({A})=e;}}"
            spr = A | B << 5
            if k == 339: return f"G({D})=" + {1: "c->xer", 8: "c->lr", 9: "c->ctr"}.get(spr, f"sim_spr(c,{spr})") + ";"
            if k == 467: return {1: f"c->xer=G({D});", 8: f"c->lr=G({D});", 9: f"c->ctr=G({D});"}.get(spr, f"sim_mtspr(c,{spr},G({D}));")
            if k == 371: return f"G({D})=(u32)(sim_tb()>>{32 if spr == 269 else 0});"
            if k == 19: return f"G({D})=c->cr;"
            if k == 144:
                m = sum(15 << (28 - 4*q) for q in range(8) if x >> (19 - q) & 1); return f"c->cr=(c->cr&{~m & 0xFFFFFFFF:#x}u)|(G({D})&{m:#x}u);"
            if k == 83: return f"G({D})=c->msr;"
            if k == 146: return f"c->msr=G({D});"
            if k == 595: return f"G({D})=0;"
            if k in (210, 598, 54, 86, 246, 278, 470, 982, 854, 566): return ";"
            if k == 1014: return f"dcbz({ex});"
            return None
        if op == 19:
            k = x >> 1 & 0x3FF
            o = {193: "crb(c,{a})^crb(c,{b})", 449: "crb(c,{a})|crb(c,{b})", 257: "crb(c,{a})&crb(c,{b})", 33: "~(crb(c,{a})|crb(c,{b}))",
                 289: "~(crb(c,{a})^crb(c,{b}))", 129: "crb(c,{a})&~crb(c,{b})", 417: "crb(c,{a})|~crb(c,{b})", 225: "~(crb(c,{a})&crb(c,{b}))"}
            if k in o: return f"crw(c,{D},{o[k].format(a=A, b=B)});"
            if k == 0: return f"crs(c,{D>>2},c->cr>>{28 - 4*(A>>2)}&15);"
            if k == 150: return ";"
            return None
        if op == 17: return ";"
        a_, b_, c_ = f"F0({A})", f"F0({B})", f"F0({Cc})"
        if op == 59:
            k = x >> 1 & 31
            e = {18: f"{a_}/{b_}", 20: f"{a_}-{b_}", 21: f"{a_}+{b_}", 24: f"1.0/{b_}", 25: f"{a_}*{c_}", 28: f"std::fma({a_},{c_},-{b_})",
                 29: f"std::fma({a_},{c_},{b_})", 30: f"-std::fma({a_},{c_},-{b_})", 31: f"-std::fma({a_},{c_},{b_})"}.get(k)
            return e and f"isi(c,{D},{e});"
        if op == 63:
            k, k5 = x >> 1 & 0x3FF, x >> 1 & 31
            if k in (0, 32): return f"cmpF(c,{D>>2},{a_},{b_});"
            if k == 12: return f"isi(c,{D},{b_});"
            if k == 14: return f"FR({D})=fctiw({b_},false);"
            if k == 15: return f"FR({D})=fctiw({b_},true);"
            if k == 40: return f"FR({D})=FR({B})^0x8000000000000000ull;"
            if k == 72: return f"FR({D})=FR({B});"
            if k == 136: return f"FR({D})=FR({B})|0x8000000000000000ull;"
            if k == 264: return f"FR({D})=FR({B})&0x7FFFFFFFFFFFFFFFull;"
            if k == 583: return f"FR({D})=0xFFF8000000000000ull|c->fpscr;"
            if k == 711: return f"c->fpscr=(u32)FR({B});"
            if k in (38, 70, 134): return ";"
            e = {18: f"{a_}/{b_}", 20: f"{a_}-{b_}", 21: f"{a_}+{b_}", 25: f"{a_}*{c_}", 26: f"1.0/std::sqrt({b_})", 28: f"std::fma({a_},{c_},-{b_})",
                 29: f"std::fma({a_},{c_},{b_})", 30: f"-std::fma({a_},{c_},-{b_})", 31: f"-std::fma({a_},{c_},{b_})", 23: f"({a_}>=-0.0?{c_}:{b_})"}.get(k5)
            return e and f"F0({D})={e};"
        if op == 4:
            k, k5 = x >> 1 & 0x3FF, x >> 1 & 31
            a1, b1, c1 = f"F1({A})", f"F1({B})", f"F1({Cc})"
            if k5 in (6, 7):
                W, I = x >> 10 & 1, x >> 7 & 7; up = k >> 5 & 1
                return f"{{u32 e={ex}; {'psql' if k5 == 6 else 'psqst'}(c,{D},e,{W},{I});" + (f" G({A})=e;" if up else "") + "}"
            if k in (0, 32): return f"cmpF(c,{D>>2},{a_},{b_});"
            if k in (64, 96): return f"cmpF(c,{D>>2},{a1},{b1});"
            if k == 1014: return f"dcbz({ex});"
            P = lambda p, q: f"{{double p={p},q={q}; F0({D})=p; F1({D})=q;}}"
            if k == 40: return P(f"-{b_}", f"-{b1}")
            if k == 72: return P(b_, b1)
            if k == 136: return P(f"-std::fabs({b_})", f"-std::fabs({b1})")
            if k == 264: return P(f"std::fabs({b_})", f"std::fabs({b1})")
            if k == 528: return P(a_, b_)
            if k == 560: return P(a_, b1)
            if k == 592: return P(a1, b_)
            if k == 624: return P(a1, b1)
            T = lambda f: f"pas(c,{D},{f(a_, b_, c_)},{f(a1, b1, c1)});"
            fma = lambda a, c, b: f"std::fma({a},{c},{b})"
            t = {10: lambda: f"pas(c,{D},{a_}+{b1},{c1});", 11: lambda: f"pas(c,{D},{c_},{a_}+{b1});",
                 12: lambda: f"pas(c,{D},{a_}*{c_},{a1}*{c_});", 13: lambda: f"pas(c,{D},{a_}*{c1},{a1}*{c1});",
                 14: lambda: f"pas(c,{D},{fma(a_, c_, b_)},{fma(a1, c_, b1)});", 15: lambda: f"pas(c,{D},{fma(a_, c1, b_)},{fma(a1, c1, b1)});",
                 18: lambda: T(lambda a, b, c: f"{a}/{b}"), 20: lambda: T(lambda a, b, c: f"{a}-{b}"), 21: lambda: T(lambda a, b, c: f"{a}+{b}"),
                 23: lambda: T(lambda a, b, c: f"({a}>=-0.0?{c}:{b})"), 24: lambda: T(lambda a, b, c: f"1.0/{b}"), 25: lambda: T(lambda a, b, c: f"{a}*{c}"),
                 26: lambda: T(lambda a, b, c: f"1.0/std::sqrt({b})"), 28: lambda: T(lambda a, b, c: fma(a, c, "-"+b)), 29: lambda: T(lambda a, b, c: fma(a, c, b)),
                 30: lambda: T(lambda a, b, c: "-" + fma(a, c, "-"+b)), 31: lambda: T(lambda a, b, c: "-" + fma(a, c, b))}.get(k5)
            return t and t()
        return None

    aneh = {}
    def fungsi(a, e):
        """kembalikan (teks, himpunan fungsi yang dirujuk)"""
        tuju, rujuk, lab = [], set(), set()
        for p in range(a, e, 4):
            x = w[p]; t = cabang(x, p)
            if t is not None and not x & 1 and a <= t < e: lab.add(t)
            if x & 0xFC0007FE == 0x4C000420 and not x & 1:
                tb = {t for t in tabel(p, a)}; lab |= {t for t in tb if a <= t < e}
                rujuk |= {t for t in tb if t in mulai and not a <= t < e}
        def ke(t):
            if a <= t < e: return f"goto L{t:08X};"
            if t not in mulai: return f"sim_henti(c,{t:#x}u,\"tujuan cabang di luar kode\");"
            rujuk.add(t); return f"[[clang::musttail]] return func_{t:08X}(c);"
        out = [f'extern "C" void func_{a:08X}(C *c) {{']
        for p in range(a, e, 4):
            x = w[p]; op = x >> 26; t = cabang(x, p); pre = f"L{p:08X}: " if p in lab else ""
            if op == 18:
                if x & 1:
                    if t in w: rujuk.add(t); s = f"c->lr={p+4:#x}u; func_{t:08X}(c);"
                    else: s = f"sim_henti(c,{p:#x}u,\"bl di luar kode\");"
                else: s = ke(t)
            elif op == 16:
                k = syarat(x >> 21 & 31, x >> 16 & 31)
                if x & 1: rujuk.add(t); s = f"if ({k}) {{ c->lr={p+4:#x}u; func_{t:08X}(c); }}"
                else: s = f"if ({k}) {{ {ke(t)} }}"
            elif op == 19 and x >> 1 & 0x3FF in (16, 528):
                k = syarat(x >> 21 & 31, x >> 16 & 31); ctr = x >> 1 & 0x3FF == 528
                if x & 1: q = f"{{ u32 t=c->{'ctr' if ctr else 'lr'}; c->lr={p+4:#x}u; sim_lompat(c,t); }}"
                elif not ctr: q = "return;"
                else:
                    kasus = " ".join(f"case {t:#x}u: goto L{t:08X};" for t in sorted(tabel(p, a)) if a <= t < e)
                    q = f"{{ switch (c->ctr) {{ {kasus} default: break; }} sim_lompat(c,c->ctr); return; }}" if kasus else "{ [[clang::musttail]] return sim_ekor(c); }"
                s = f"if ({k}) {q}" if k != "1" else q
            elif op == 19 and x >> 1 & 0x3FF == 50: s = "return;"   # RealMode (atur BAT) dan penangan eksepsi: tidak ada padanannya
            else:
                s = satu(x, p)
                if s is None: aneh[p] = x; s = f"sim_henti(c,{p:#x}u,\"instruksi tidak dikenal\");"
            out.append(pre + s)
        if e in w: rujuk.add(e); out.append(f"[[clang::musttail]] return func_{e:08X}(c);")
        out.append("}")
        t = "\n".join(out)
        if a == PENJADWAL: t = re.sub(r"\bL(8|16|32)\(", r"MemoryInline::Read\1Slow(", t)
        return t, rujuk

    hook = {int(m, 16) for m in re.findall(r"(?:^(?:TRACE|SKIP)\(|__wrap_func_)([0-9A-F]{8})", open(p_hook).read(), re.M)}
    if hook - mulai: sys.exit("hook bukan awal fungsi: " + ", ".join(f"{a:08X}" for a in sorted(hook - mulai)))
    os.makedirs(keluar, exist_ok=True)
    for f in os.listdir(keluar):
        if f.endswith(".cpp"): os.remove(f"{keluar}/{f}")
    kepala = '#include "ppc.h"\nvoid sim_ekor(C *c);\n'
    def tulis(nama, isi):
        ada = {a for a, _, _ in isi}; r = set().union(*(x for _, _, x in isi)) | ada
        open(f"{keluar}/{nama}.cpp", "w").write(kepala + "".join(f'extern "C" void func_{a:08X}(C *);\n' for a in sorted(r)) + "\n".join(t for _, t, _ in isi) + "\n")
    blok, besar, n = [], 0, 0
    for i, a in enumerate(urut):
        e = a
        batas = urut[i+1] if i + 1 < len(urut) else max(akhir)
        while e < batas and e in w: e += 4
        t, r = fungsi(a, e)
        # yang di-hook ditaruh di berkas sendiri supaya --wrap berlaku untuk semua pemanggilnya
        if a in hook: tulis(f"hook_{a:08X}", [(a, t, r)]); continue
        blok.append((a, t, r)); besar += len(t)
        if besar > 600000: tulis(f"kode_{n:03d}", blok); blok, besar, n = [], 0, n + 1
    if blok: tulis(f"kode_{n:03d}", blok)
    with open(f"{keluar}/tabel.cpp", "w") as f:
        f.write("#include <stdint.h>\nstruct CpuContext; struct RegEntry { uint32_t address; void (*fn)(CpuContext *); };\n")
        f.write("".join(f'extern "C" void func_{a:08X}(CpuContext *);\n' for a in urut))
        f.write("extern const RegEntry g_regTable[]; const RegEntry g_regTable[] = {\n" + "".join(f"{{{a:#x}u, func_{a:08X}}},\n" for a in urut) + "};\n")
        f.write(f"extern const uint32_t g_regCount; const uint32_t g_regCount = {len(urut)};\n")
    print("berkas", n + 1 + len(hook), "instruksi tidak dikenal", len(aneh))
    for p in sorted(aneh)[:400:20]: print(f"  {p:08X}: {aneh[p]:08X} di fungsi {urut[bisect.bisect_right(urut, p)-1]:08X}")


if __name__ == "__main__":
    if len(sys.argv) != 5: sys.exit(__doc__)
    main(*sys.argv[1:])
