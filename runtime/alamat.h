// Alamat di main.dol MW3 (SM8E52 rev 0). Dicari tools/siapkan.py dari InazumaWii.elf, sisanya dari disassembly.
// Kode game sendiri ada di modul iw5_revf_rel.rel, ditautkan tetap di kModul.
#pragma once
#include <stdint.h>

enum : uint32_t {
    // mulai
    kMulai = 0x80006310,            // __start
    kTumpukan = 0x8024A870,         // _stack_addr (0x80006560 mengisi r1 dengan nilai yang sama)
    kModul = 0x8036C000,            // alamat modul campaign yang diterjemahkan (lihat README)
    kModulAkhir = 0x8094BB34,
    kAwalSdk = 0x800AA470,          // sebelum ini: pemuat, pustaka C, dan pustaka jaringan
    kAkhirSdk = 0x80110000,         // sesudah KPAD

    // penjadwal
    kRunQueueBits = 0x80239638,
    kRunQueueHint = 0x80239634,
    kReschedule = 0x80239630,       // hitungan OSDisableScheduler
    kPemanggilSaveContext = 0x800B6010,   // alamat kembali OSSaveContext di dalam SelectThread (800B5F10)
    kOSWakeupThread = 0x800B6D50,

    // alarm
    kAlarmQueue = 0x802395B0,       // head, tail
    kGetTime = 0x800B78E0,          // __OSGetSystemTime
    kInsertAlarm = 0x800ABB80,
    kSleepAlarmHandler = 0x800B7780,

    // layar
    kRetraceCount = 0x80239784,
    kPreRetrace = 0x80239758,
    kPostRetrace = 0x80239754,
    kRetraceQueue = 0x80239760,
    kFlushFlag = 0x80239780,

    // grafis
    kDrawDone = 0x802397F8,         // byte
    kDrawDoneCB = 0x802397FC,
    kFinishQueue = 0x802397F0,
    kTokenCB = 0x80239800,

    // suara
    kAXSiap = 0x80239960,           // __init milik AX: AXInit/AXInitEx selesai
    kAXPB = 0x80239A70,
    kAXJumlahVoice = 0x80239A7C,
    kAXOutNewFrame = 0x800D50E0,
    kAXOutAiCallback = 0x800D5340,
    kAIDCallback = 0x80239958,
};
