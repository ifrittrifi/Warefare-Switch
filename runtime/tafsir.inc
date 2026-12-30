// Penafsir kode PowerPC yang dimuat saat jalan. Bank suara EA (AEMS, berkas .abk) membawa program kecil yang menyambung
// fungsi-fungsi SNDAEMSI_*; alamatnya baru ada sesudah bank dimuat, jadi tidak ikut diterjemahkan. Program di bank yang
// sudah diperiksa hanya memakai 11 jenis instruksi; yang lain dilaporkan, bukan ditebak. Disertakan dari guest.cpp.
extern "C" bool mw3_tafsir(uint32_t pc, CpuContext *c) {
    if ((pc & 3) || !guest_ptr(pc, 4) || pc < 0x80004000u) return false;
    const uint32_t awal = pc;
    for (uint32_t langkah = 0; langkah < 1000000; langkah++) {
        const uint8_t *p = guest_ptr(pc, 4);
        const uint32_t x = p ? be32(p) : 0, d = x >> 21 & 31, a = x >> 16 & 31, b = x >> 11 & 31;
        const uint32_t imm = uint32_t(int32_t(int16_t(x))), ea = (a ? c->gpr[a] : 0) + imm;
        const uint32_t spr = a | b << 5;
        switch (x >> 26) {
            case 14: c->gpr[d] = ea; break;                                                          // addi
            case 15: c->gpr[d] = (a ? c->gpr[a] : 0) + (x << 16); break;                             // addis
            case 24: c->gpr[a] = c->gpr[d] | (x & 0xFFFF); break;                                    // ori
            case 32: c->gpr[d] = MemoryInline::Read32Slow(ea); break;                                // lwz
            case 36: MemoryInline::Write32Slow(ea, c->gpr[d]); break;                                // stw
            case 37: { const uint32_t e = c->gpr[a] + imm; MemoryInline::Write32Slow(e, c->gpr[d]); c->gpr[a] = e; break; }   // stwu
            case 31:
                if ((x & 0x7FF) == 444 << 1) c->gpr[a] = c->gpr[d] | c->gpr[b];                       // or
                else if ((x & 0x7FF) == 467 << 1 && spr == 8) c->lr = c->gpr[d];                      // mtlr
                else if ((x & 0x7FF) == 467 << 1 && spr == 9) c->ctr = c->gpr[d];                     // mtctr
                else if ((x & 0x7FF) == 339 << 1 && spr == 8) c->gpr[d] = c->lr;                      // mflr
                else goto asing;
                break;
            case 19:
                if (x == 0x4E800020u) return true;                                                   // blr
                if (x == 0x4E800421u) {                                                              // bctrl
                    const uint32_t ke = c->ctr;
                    c->lr = pc + 4;
                    const TranslatedFunctionInfo *f = TranslatedFunctionRegistry::FindByAddressPtr(ke);
                    if (f) f->rawCpuInvoker(c);
                    else if (!mw3_tafsir(ke, c)) missing("kode yang dimuat memanggil", ke, c);
                    break;
                }
                goto asing;
            default:
            asing:
                host_log("[tafsir] instruksi 0x%08X di 0x%08X belum dikenal (masuk di 0x%08X)", x, pc, awal);
                return false;
        }
        pc += 4;
    }
    host_log("[tafsir] kode di 0x%08X tidak pernah selesai", awal);
    return false;
}
