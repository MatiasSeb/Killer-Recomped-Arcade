// cpu_interp.cpp — intérprete R4600 (MIPS III, LE) + despachador híbrido intérprete/recompilado.
//
// Reglas que comparten intérprete y código recompilado (necesarias para que el juego se
// comporte igual en ambos modos y, a futuro, para netplay determinista):
//   * Cada instrucción ejecutada cuesta 1 ciclo (el recompilado cobra el bloque completo al
//     entrar, y devuelve 1 ciclo si un branch-likely anula su delay slot).
//   * Los eventos (líneas de video, IDE, timer) y las interrupciones SOLO se atienden en
//     "puntos de poll": entrada de función (jal/jalr o j a una entrada registrada) y saltos
//     tomados hacia atrás.
#include "ki_cpu.h"
#include "machine.h"
#include "../common/mips.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <vector>

using namespace mips;

// ------------------------------------------------------------------ tabla de funciones recompiladas
namespace {
struct RecState { uint32_t stamp; int8_t valid; };   // valid: -1 sin comprobar, 0 no, 1 sí
std::vector<int32_t> g_idx_ram1, g_idx_ram2, g_idx_rom;
std::vector<RecState> g_rec_state;
bool g_rec_enabled = true;
uint64_t g_stat_rec_calls = 0, g_stat_interp_calls = 0;
}

uint32_t g_code_gen = 1;

// ------------------------------------------------------------------ TLB (48 pares de páginas)
uint32_t* g_tlb_map = nullptr;
static std::vector<uint32_t> g_tlb_map_storage(1u << 20, 0);
static std::vector<uint32_t> g_tlb_filled;     // páginas virtuales escritas en g_tlb_map
static struct TlbInit { TlbInit() { g_tlb_map = g_tlb_map_storage.data(); } } g_tlb_init;

void ki_tlb_rebuild(KiCpu* c) {
    for (uint32_t p : g_tlb_filled) g_tlb_map[p] = 0;
    g_tlb_filled.clear();
    uint32_t asid = (uint32_t)c->cp0[CP0_ENTRYHI] & 0xFF;
    for (int i = 47; i >= 0; --i) {            // la entrada de índice menor gana si hay solapes
        uint32_t pm = c->tlb[i][0] & 0x01FFE000u, hi = c->tlb[i][1];
        bool global = (c->tlb[i][2] & c->tlb[i][3] & 1) != 0;
        if (!global && (hi & 0xFF) != asid) continue;
        uint32_t size = ((pm >> 13) + 1) << 12;     // tamaño de cada página del par
        uint32_t base = hi & ~0x1FFFu & ~pm;
        for (int half = 0; half < 2; ++half) {
            uint32_t lo = c->tlb[i][2 + half];
            if (!(lo & 2)) continue;                  // V
            uint32_t pa = ((lo >> 6) << 12) & ~(size - 1);
            uint32_t va = base + half * size;
            if (va - 0x80000000u < 0x40000000u) continue;   // kseg0/1 no se traducen
            for (uint32_t off = 0; off < size; off += 0x1000) {
                uint32_t vp = (va + off) >> 12;
                if (!g_tlb_map[vp]) g_tlb_filled.push_back(vp);
                g_tlb_map[vp] = ((pa + off) & ~0xFFFu) | 1u;
            }
        }
    }
}

static uint32_t tlb_probe(KiCpu* c) {
    uint32_t hi = (uint32_t)c->cp0[CP0_ENTRYHI];
    for (uint32_t i = 0; i < 48; ++i) {
        uint32_t pm = c->tlb[i][0] & 0x01FFE000u, mask = ~0x1FFFu & ~pm;
        bool global = (c->tlb[i][2] & c->tlb[i][3] & 1) != 0;
        if (((c->tlb[i][1] ^ hi) & mask) == 0 && (global || ((c->tlb[i][1] ^ hi) & 0xFF) == 0)) return i;
    }
    return 0x80000000u;
}

uint32_t ki_tlb_miss(uint32_t va) {
    static int warned = 0;
    if (warned < 16) { fprintf(stderr, "[tlb] fallo de TLB en %08x (se usa traducción directa)\n", va); ++warned; }
    return va & 0x1FFFFFFFu;
}

static int32_t* rec_slot(uint32_t pa) {
    if (pa & 3) return nullptr;
    if (pa - KI_RAM2_BASE < KI_RAM2_SIZE) return &g_idx_ram2[(pa - KI_RAM2_BASE) >> 2];
    if (pa < KI_RAM1_SIZE) return &g_idx_ram1[pa >> 2];
    if (pa - KI_ROM_BASE < KI_ROM_SIZE) return &g_idx_rom[(pa - KI_ROM_BASE) >> 2];
    return nullptr;
}

void ki_rec_init(bool enabled) {
    g_rec_enabled = enabled;
    g_idx_ram1.assign(KI_RAM1_SIZE / 4, -1);
    g_idx_ram2.assign(KI_RAM2_SIZE / 4, -1);
    g_idx_rom.assign(KI_ROM_SIZE / 4, -1);
    g_rec_state.assign(ki_rec_count, RecState{0, -1});
    if (!enabled) return;
    for (uint32_t i = 0; i < ki_rec_count; ++i) {
        const KiRecEntry& e = ki_rec_table[i];
        if (int32_t* s = rec_slot(e.addr)) *s = (int32_t)i;
        for (uint32_t a = e.start; a < e.end; a += 64) {      // marcar líneas de código
            if (a - KI_RAM2_BASE < KI_RAM2_SIZE) g_codeline2[(a - KI_RAM2_BASE) >> 6] = 1;
            else if (a < KI_RAM1_SIZE) g_codeline1[a >> 6] = 1;
        }
        if (e.end > e.start) {
            uint32_t last = e.end - 1;
            if (last - KI_RAM2_BASE < KI_RAM2_SIZE) g_codeline2[(last - KI_RAM2_BASE) >> 6] = 1;
            else if (last < KI_RAM1_SIZE) g_codeline1[last >> 6] = 1;
        }
    }
    fprintf(stderr, "[rec] %u funciones recompiladas (%s)\n", ki_rec_count, ki_rec_source);
}

uint64_t ki_rec_stat_rec_calls() { return g_stat_rec_calls; }
uint64_t ki_rec_stat_interp_calls() { return g_stat_interp_calls; }

// Devuelve la entrada recompilada válida para 'va' o nullptr.
static const KiRecEntry* rec_lookup(uint32_t va) {
    if (!g_rec_enabled || ki_rec_count == 0) return nullptr;
    uint32_t pa = ki_pa(va);
    int32_t* s = rec_slot(pa);
    if (!s || *s < 0) return nullptr;
    const KiRecEntry& e = ki_rec_table[*s];
    RecState& st = g_rec_state[*s];
    if (st.valid < 0 || st.stamp != g_code_gen) {
        // ¿el contenido actual de memoria coincide con lo que se recompiló?
        bool ok = true;
        const uint32_t* want = &ki_rec_words[e.words_off];
        for (uint32_t a = e.start, k = 0; a < e.end; a += 4, ++k) {
            uint32_t have;
            if (uint8_t* p = ki_ram_ptr(a)) memcpy(&have, p, 4);
            else have = ki_bus_read(a, 4);
            if (have != want[k]) { ok = false; break; }
        }
        st.valid = ok ? 1 : 0;
        st.stamp = g_code_gen;
    }
    return st.valid ? &e : nullptr;
}

bool ki_is_rec_entry(uint32_t va) { return rec_lookup(va) != nullptr; }

// ------------------------------------------------------------------ interrupciones / excepciones
static inline uint32_t status(KiCpu* c) { return (uint32_t)c->cp0[CP0_STATUS]; }

static inline bool irq_pending(KiCpu* c) {
    uint32_t sr = status(c);
    if (!(sr & SR_IE) || (sr & (SR_EXL | SR_ERL))) return false;
    uint32_t cause = (uint32_t)c->cp0[CP0_CAUSE];
    return (cause & sr & 0xFF00) != 0;
}

void ki_set_irq_line(KiCpu* c, int line, bool state) {
    uint32_t bit = 1u << (10 + line);
    if (state) c->cp0[CP0_CAUSE] |= bit; else c->cp0[CP0_CAUSE] &= ~(uint64_t)bit;
}

static void take_exception(KiCpu* c, uint32_t code, uint32_t pc, bool in_delay) {
    uint32_t sr = status(c);
    uint64_t cause = c->cp0[CP0_CAUSE];
    if (!(sr & SR_EXL)) {
        uint32_t epc = in_delay ? pc - 4 : pc;
        c->cp0[CP0_EPC] = (uint64_t)(int64_t)(int32_t)epc;
        if (in_delay) cause |= 0x80000000u; else cause &= ~(uint64_t)0x80000000u;
    }
    cause = (cause & ~(uint64_t)0x7C) | (code << 2);
    c->cp0[CP0_CAUSE] = cause;
    c->cp0[CP0_STATUS] = sr | SR_EXL;
    c->pc = ((sr & SR_BEV) ? 0xBFC00200u : 0x80000000u) + 0x180;
    c->branch_pending = 0;
}

void ki_eret(KiCpu* c) {
    uint32_t sr = status(c);
    if (sr & SR_ERL) { c->pc = (uint32_t)c->cp0[CP0_ERROREPC]; c->cp0[CP0_STATUS] = sr & ~SR_ERL; }
    else             { c->pc = (uint32_t)c->cp0[CP0_EPC];      c->cp0[CP0_STATUS] = sr & ~SR_EXL; }
    c->ll_bit = 0;
    c->branch_pending = 0;
    if (c->nest_depth > 0) c->eret_pending = 1;
}

// ------------------------------------------------------------------ FPU
static inline bool fr_mode(KiCpu* c) { return (status(c) & SR_FR) != 0; }
static inline uint32_t get_fw(KiCpu* c, uint32_t n) {
    if (fr_mode(c)) return (uint32_t)c->fpr[n];
    return (n & 1) ? (uint32_t)(c->fpr[n & ~1u] >> 32) : (uint32_t)c->fpr[n];
}
static inline void set_fw(KiCpu* c, uint32_t n, uint32_t v) {
    if (fr_mode(c)) { c->fpr[n] = (c->fpr[n] & 0xFFFFFFFF00000000ull) | v; return; }
    uint64_t& r = c->fpr[n & ~1u];
    if (n & 1) r = (r & 0xFFFFFFFFull) | ((uint64_t)v << 32);
    else       r = (r & 0xFFFFFFFF00000000ull) | v;
}
static inline uint64_t get_fl(KiCpu* c, uint32_t n) { return c->fpr[fr_mode(c) ? n : (n & ~1u)]; }
static inline void set_fl(KiCpu* c, uint32_t n, uint64_t v) { c->fpr[fr_mode(c) ? n : (n & ~1u)] = v; }
static inline float  get_fs(KiCpu* c, uint32_t n) { uint32_t w = get_fw(c, n); float f; memcpy(&f, &w, 4); return f; }
static inline void   set_fs(KiCpu* c, uint32_t n, float f) { uint32_t w; memcpy(&w, &f, 4); set_fw(c, n, w); }
static inline double get_fd(KiCpu* c, uint32_t n) { uint64_t w = get_fl(c, n); double d; memcpy(&d, &w, 8); return d; }
static inline void   set_fd(KiCpu* c, uint32_t n, double d) { uint64_t w; memcpy(&w, &d, 8); set_fl(c, n, w); }

bool ki_fpu_cond(KiCpu* c) { return (c->fcr31 >> 23) & 1; }

static double round_mode(KiCpu* c, double v, int mode) {
    switch (mode) {
    case 0: return std::nearbyint(v);
    case 1: return std::trunc(v);
    case 2: return std::ceil(v);
    default: return std::floor(v);
    }
}

static void exec_cop1(KiCpu* c, uint32_t op) {
    uint32_t fmt = FMT(op), ft = FT(op), fs = FS(op), fd = FD(op), fn = FUNCT(op);
    if (fmt < 16) {
        switch (fmt) {
        case 0: if (RT(op)) c->r[RT(op)] = S32(get_fw(c, fs)); return;                         // mfc1
        case 1: if (RT(op)) c->r[RT(op)] = get_fl(c, fs); return;                              // dmfc1
        case 2: if (RT(op)) c->r[RT(op)] = S32(fs == 31 ? c->fcr31 : (fs == 0 ? 0x00000A00u : 0)); return; // cfc1 (FCR0 = R4600)
        case 4: set_fw(c, fs, (uint32_t)c->r[RT(op)]); return;                                 // mtc1
        case 5: set_fl(c, fs, c->r[RT(op)]); return;                                           // dmtc1
        case 6: if (fs == 31) c->fcr31 = (uint32_t)c->r[RT(op)] & 0x0183FFFFu; return;         // ctc1
        default: return;
        }
    }
    int rm = c->fcr31 & 3;
    auto setcond = [&](bool v) { if (v) c->fcr31 |= 1u << 23; else c->fcr31 &= ~(1u << 23); };
    if (fmt == 16) { // .s
        float a = get_fs(c, fs), b = get_fs(c, ft);
        switch (fn) {
        case 0x00: set_fs(c, fd, a + b); return;
        case 0x01: set_fs(c, fd, a - b); return;
        case 0x02: set_fs(c, fd, a * b); return;
        case 0x03: set_fs(c, fd, a / b); return;
        case 0x04: set_fs(c, fd, std::sqrt(a)); return;
        case 0x05: set_fs(c, fd, std::fabs(a)); return;
        case 0x06: set_fs(c, fd, a); return;
        case 0x07: set_fs(c, fd, -a); return;
        case 0x08: case 0x09: case 0x0A: case 0x0B: set_fl(c, fd, (uint64_t)(int64_t)round_mode(c, a, fn & 3)); return;
        case 0x0C: case 0x0D: case 0x0E: case 0x0F: set_fw(c, fd, (uint32_t)(int32_t)round_mode(c, a, fn & 3)); return;
        case 0x21: set_fd(c, fd, (double)a); return;
        case 0x24: set_fw(c, fd, (uint32_t)(int32_t)round_mode(c, a, rm)); return;
        case 0x25: set_fl(c, fd, (uint64_t)(int64_t)round_mode(c, a, rm)); return;
        default:
            if (fn >= 0x30) {
                bool un = std::isnan(a) || std::isnan(b);
                setcond(((fn & 1) && un) || ((fn & 2) && !un && a == b) || ((fn & 4) && !un && a < b));
            }
            return;
        }
    }
    if (fmt == 17) { // .d
        double a = get_fd(c, fs), b = get_fd(c, ft);
        switch (fn) {
        case 0x00: set_fd(c, fd, a + b); return;
        case 0x01: set_fd(c, fd, a - b); return;
        case 0x02: set_fd(c, fd, a * b); return;
        case 0x03: set_fd(c, fd, a / b); return;
        case 0x04: set_fd(c, fd, std::sqrt(a)); return;
        case 0x05: set_fd(c, fd, std::fabs(a)); return;
        case 0x06: set_fd(c, fd, a); return;
        case 0x07: set_fd(c, fd, -a); return;
        case 0x08: case 0x09: case 0x0A: case 0x0B: set_fl(c, fd, (uint64_t)(int64_t)round_mode(c, a, fn & 3)); return;
        case 0x0C: case 0x0D: case 0x0E: case 0x0F: set_fw(c, fd, (uint32_t)(int32_t)round_mode(c, a, fn & 3)); return;
        case 0x20: set_fs(c, fd, (float)a); return;
        case 0x24: set_fw(c, fd, (uint32_t)(int32_t)round_mode(c, a, rm)); return;
        case 0x25: set_fl(c, fd, (uint64_t)(int64_t)round_mode(c, a, rm)); return;
        default:
            if (fn >= 0x30) {
                bool un = std::isnan(a) || std::isnan(b);
                setcond(((fn & 1) && un) || ((fn & 2) && !un && a == b) || ((fn & 4) && !un && a < b));
            }
            return;
        }
    }
    if (fmt == 20) { // .w
        int32_t w = (int32_t)get_fw(c, fs);
        if (fn == 0x20) set_fs(c, fd, (float)w);
        else if (fn == 0x21) set_fd(c, fd, (double)w);
        return;
    }
    if (fmt == 21) { // .l
        int64_t l = (int64_t)get_fl(c, fs);
        if (fn == 0x20) set_fs(c, fd, (float)l);
        else if (fn == 0x21) set_fd(c, fd, (double)l);
        return;
    }
}

// ------------------------------------------------------------------ COP0
static uint64_t read_cp0(KiCpu* c, uint32_t n) {
    switch (n) {
    case CP0_COUNT:  return S32((uint32_t)(ki_cycles(c) / 2 + c->count_offset));
    case CP0_RANDOM: return 47 - (ki_cycles(c) % (48 - ((uint32_t)c->cp0[CP0_WIRED] & 63)));
    default: return c->cp0[n];
    }
}

static void write_cp0(KiCpu* c, uint32_t n, uint64_t v) {
    switch (n) {
    case CP0_COUNT:   c->count_offset = (int64_t)(uint32_t)v - (int64_t)(ki_cycles(c) / 2); return;
    case CP0_COMPARE: c->cp0[CP0_COMPARE] = (uint32_t)v; c->cp0[CP0_CAUSE] &= ~(uint64_t)0x8000; return;
    case CP0_CAUSE:   c->cp0[CP0_CAUSE] = (c->cp0[CP0_CAUSE] & ~(uint64_t)0x300) | (v & 0x300); return;
    case CP0_PRID:    return;
    case CP0_ENTRYHI: {
        uint64_t old = c->cp0[CP0_ENTRYHI];
        c->cp0[CP0_ENTRYHI] = v;
        if ((old & 0xFF) != (v & 0xFF)) ki_tlb_rebuild(c);   // cambio de ASID
        return;
    }
    case CP0_STATUS:  c->cp0[CP0_STATUS] = (uint32_t)v; return;
    default:          c->cp0[n] = v; return;
    }
}

static void exec_cop0(KiCpu* c, uint32_t op) {
    if (op & 0x02000000) {
        switch (FUNCT(op)) {
        case 0x01: { uint32_t i = (uint32_t)c->cp0[CP0_INDEX] % 48; // tlbr
            c->cp0[CP0_PAGEMASK] = c->tlb[i][0]; c->cp0[CP0_ENTRYHI] = c->tlb[i][1];
            c->cp0[CP0_ENTRYLO0] = c->tlb[i][2]; c->cp0[CP0_ENTRYLO1] = c->tlb[i][3]; return; }
        case 0x02: case 0x06: { uint32_t i = (FUNCT(op) == 2 ? (uint32_t)c->cp0[CP0_INDEX] : (uint32_t)read_cp0(c, CP0_RANDOM)) % 48;
            c->tlb[i][0] = (uint32_t)c->cp0[CP0_PAGEMASK]; c->tlb[i][1] = (uint32_t)c->cp0[CP0_ENTRYHI];
            c->tlb[i][2] = (uint32_t)c->cp0[CP0_ENTRYLO0]; c->tlb[i][3] = (uint32_t)c->cp0[CP0_ENTRYLO1];
            ki_tlb_rebuild(c); return; }
        case 0x08: c->cp0[CP0_INDEX] = tlb_probe(c); return;          // tlbp
        default: return;
        }
    }
    switch (RS(op)) {
    case 0: if (RT(op)) c->r[RT(op)] = S32((uint32_t)read_cp0(c, RD(op))); return;
    case 1: if (RT(op)) c->r[RT(op)] = read_cp0(c, RD(op)); return;
    case 4: write_cp0(c, RD(op), S32((uint32_t)c->r[RT(op)])); return;
    case 5: write_cp0(c, RD(op), c->r[RT(op)]); return;
    default: return;
    }
}

// ------------------------------------------------------------------ instrucciones simples
// Devuelve un código de excepción (>=0) o -1 si no hubo excepción.
static int exec_simple(KiCpu* c, uint32_t op, uint32_t pc) {
    (void)pc;
    uint64_t* r = c->r;
    const uint32_t rs = RS(op), rt = RT(op), rd = RD(op), sa = SA(op);
    const int32_t simm = IMMS(op);
    const uint32_t addr = (uint32_t)r[rs] + (uint32_t)simm;
    auto W = [&](uint32_t reg, uint64_t v) { if (reg) r[reg] = v; };
    switch (OP(op)) {
    case 0x00:
        switch (FUNCT(op)) {
        case 0x00: W(rd, S32((uint32_t)r[rt] << sa)); return -1;
        case 0x02: W(rd, S32((uint32_t)r[rt] >> sa)); return -1;
        case 0x03: W(rd, S32((int32_t)(uint32_t)r[rt] >> sa)); return -1;
        case 0x04: W(rd, S32((uint32_t)r[rt] << (r[rs] & 31))); return -1;
        case 0x06: W(rd, S32((uint32_t)r[rt] >> (r[rs] & 31))); return -1;
        case 0x07: W(rd, S32((int32_t)(uint32_t)r[rt] >> (r[rs] & 31))); return -1;
        case 0x0A: if (r[rt] == 0) W(rd, r[rs]); return -1;  // movz (MIPS IV, por si acaso)
        case 0x0B: if (r[rt] != 0) W(rd, r[rs]); return -1;  // movn
        case 0x0C: return EXC_SYS;
        case 0x0D: return EXC_BP;
        case 0x0F: return -1;                                 // sync
        case 0x10: W(rd, c->hi); return -1;
        case 0x11: c->hi = r[rs]; return -1;
        case 0x12: W(rd, c->lo); return -1;
        case 0x13: c->lo = r[rs]; return -1;
        case 0x14: W(rd, r[rt] << (r[rs] & 63)); return -1;
        case 0x16: W(rd, r[rt] >> (r[rs] & 63)); return -1;
        case 0x17: W(rd, (uint64_t)((int64_t)r[rt] >> (r[rs] & 63))); return -1;
        case 0x18: { int64_t p = (int64_t)(int32_t)r[rs] * (int64_t)(int32_t)r[rt];
                     c->lo = S32((uint32_t)p); c->hi = S32((uint32_t)((uint64_t)p >> 32)); return -1; }
        case 0x19: { uint64_t p = (uint64_t)(uint32_t)r[rs] * (uint64_t)(uint32_t)r[rt];
                     c->lo = S32((uint32_t)p); c->hi = S32((uint32_t)(p >> 32)); return -1; }
        case 0x1A: { int32_t a = (int32_t)r[rs], b = (int32_t)r[rt];
                     if (b == 0) { c->lo = S32(a < 0 ? 1 : 0xFFFFFFFFu); c->hi = S32((uint32_t)a); }
                     else if (a == INT32_MIN && b == -1) { c->lo = S32((uint32_t)a); c->hi = 0; }
                     else { c->lo = S32((uint32_t)(a / b)); c->hi = S32((uint32_t)(a % b)); }
                     return -1; }
        case 0x1B: { uint32_t a = (uint32_t)r[rs], b = (uint32_t)r[rt];
                     if (b == 0) { c->lo = S32(0xFFFFFFFFu); c->hi = S32(a); }
                     else { c->lo = S32(a / b); c->hi = S32(a % b); }
                     return -1; }
        case 0x1C: { __int128 p = (__int128)(int64_t)r[rs] * (int64_t)r[rt];
                     c->lo = (uint64_t)p; c->hi = (uint64_t)(p >> 64); return -1; }
        case 0x1D: { unsigned __int128 p = (unsigned __int128)r[rs] * r[rt];
                     c->lo = (uint64_t)p; c->hi = (uint64_t)(p >> 64); return -1; }
        case 0x1E: { int64_t a = (int64_t)r[rs], b = (int64_t)r[rt];
                     if (b == 0) { c->lo = a < 0 ? 1 : ~0ull; c->hi = (uint64_t)a; }
                     else if (a == INT64_MIN && b == -1) { c->lo = (uint64_t)a; c->hi = 0; }
                     else { c->lo = (uint64_t)(a / b); c->hi = (uint64_t)(a % b); }
                     return -1; }
        case 0x1F: { uint64_t a = r[rs], b = r[rt];
                     if (b == 0) { c->lo = ~0ull; c->hi = a; } else { c->lo = a / b; c->hi = a % b; }
                     return -1; }
        case 0x20: case 0x21: W(rd, S32((uint32_t)r[rs] + (uint32_t)r[rt])); return -1;   // add trata el overflow como addu
        case 0x22: case 0x23: W(rd, S32((uint32_t)r[rs] - (uint32_t)r[rt])); return -1;
        case 0x24: W(rd, r[rs] & r[rt]); return -1;
        case 0x25: W(rd, r[rs] | r[rt]); return -1;
        case 0x26: W(rd, r[rs] ^ r[rt]); return -1;
        case 0x27: W(rd, ~(r[rs] | r[rt])); return -1;
        case 0x2A: W(rd, (int64_t)r[rs] < (int64_t)r[rt]); return -1;
        case 0x2B: W(rd, r[rs] < r[rt]); return -1;
        case 0x2C: case 0x2D: W(rd, r[rs] + r[rt]); return -1;
        case 0x2E: case 0x2F: W(rd, r[rs] - r[rt]); return -1;
        case 0x30: return ((int64_t)r[rs] >= (int64_t)r[rt]) ? (int)EXC_TR : -1;
        case 0x31: return (r[rs] >= r[rt]) ? (int)EXC_TR : -1;
        case 0x32: return ((int64_t)r[rs] < (int64_t)r[rt]) ? (int)EXC_TR : -1;
        case 0x33: return (r[rs] < r[rt]) ? (int)EXC_TR : -1;
        case 0x34: return (r[rs] == r[rt]) ? (int)EXC_TR : -1;
        case 0x36: return (r[rs] != r[rt]) ? (int)EXC_TR : -1;
        case 0x38: W(rd, r[rt] << sa); return -1;
        case 0x3A: W(rd, r[rt] >> sa); return -1;
        case 0x3B: W(rd, (uint64_t)((int64_t)r[rt] >> sa)); return -1;
        case 0x3C: W(rd, r[rt] << (sa + 32)); return -1;
        case 0x3E: W(rd, r[rt] >> (sa + 32)); return -1;
        case 0x3F: W(rd, (uint64_t)((int64_t)r[rt] >> (sa + 32))); return -1;
        default: return EXC_RI;
        }
    case 0x01: {  // traps inmediatos (los branches se tratan fuera)
        int64_t a = (int64_t)r[rs]; int64_t b = simm;
        switch (rt) {
        case 0x08: return a >= b ? (int)EXC_TR : -1;
        case 0x09: return (uint64_t)a >= (uint64_t)b ? (int)EXC_TR : -1;
        case 0x0A: return a < b ? (int)EXC_TR : -1;
        case 0x0B: return (uint64_t)a < (uint64_t)b ? (int)EXC_TR : -1;
        case 0x0C: return a == b ? (int)EXC_TR : -1;
        case 0x0E: return a != b ? (int)EXC_TR : -1;
        default: return EXC_RI;
        }
    }
    case 0x08: case 0x09: W(rt, S32((uint32_t)r[rs] + (uint32_t)simm)); return -1;
    case 0x0A: W(rt, (int64_t)r[rs] < (int64_t)simm); return -1;
    case 0x0B: W(rt, r[rs] < (uint64_t)(int64_t)simm); return -1;
    case 0x0C: W(rt, r[rs] & IMMU(op)); return -1;
    case 0x0D: W(rt, r[rs] | IMMU(op)); return -1;
    case 0x0E: W(rt, r[rs] ^ IMMU(op)); return -1;
    case 0x0F: W(rt, S32(IMMU(op) << 16)); return -1;
    case 0x10: exec_cop0(c, op); return -1;
    case 0x11: exec_cop1(c, op); return -1;
    case 0x18: case 0x19: W(rt, r[rs] + (uint64_t)(int64_t)simm); return -1;
    case 0x1A: { // ldl (LE)
        uint32_t sh = (7 - (addr & 7)) * 8; uint64_t m = ki_ld(c, addr & ~7u);
        uint64_t keep = sh ? (r[rt] & ((1ull << sh) - 1)) : 0;
        W(rt, (m << sh) | keep); return -1; }
    case 0x1B: { // ldr (LE)
        uint32_t sh = (addr & 7) * 8; uint64_t m = ki_ld(c, addr & ~7u);
        uint64_t keep = sh ? (r[rt] & ~(~0ull >> sh)) : 0;
        W(rt, (m >> sh) | keep); return -1; }
    case 0x20: W(rt, (uint64_t)(int64_t)(int8_t)ki_lbu(c, addr)); return -1;
    case 0x21: W(rt, (uint64_t)(int64_t)(int16_t)ki_lhu(c, addr)); return -1;
    case 0x22: { // lwl (LE)
        uint32_t sh = (3 - (addr & 3)) * 8; uint32_t m = ki_lw(c, addr & ~3u);
        uint32_t keep = sh ? ((uint32_t)r[rt] & ((1u << sh) - 1)) : 0;
        W(rt, S32((m << sh) | keep)); return -1; }
    case 0x23: W(rt, S32(ki_lw(c, addr))); return -1;
    case 0x24: W(rt, ki_lbu(c, addr)); return -1;
    case 0x25: W(rt, ki_lhu(c, addr)); return -1;
    case 0x26: { // lwr (LE)
        uint32_t sh = (addr & 3) * 8; uint32_t m = ki_lw(c, addr & ~3u);
        uint32_t keep = sh ? ((uint32_t)r[rt] & ~(0xFFFFFFFFu >> sh)) : 0;
        W(rt, S32((m >> sh) | keep)); return -1; }
    case 0x27: W(rt, ki_lw(c, addr)); return -1;
    case 0x28: ki_sb(c, addr, (uint8_t)r[rt]); return -1;
    case 0x29: ki_sh(c, addr, (uint16_t)r[rt]); return -1;
    case 0x2A: { // swl (LE)
        uint32_t sh = (3 - (addr & 3)) * 8; uint32_t m = ki_lw(c, addr & ~3u);
        uint32_t mask = 0xFFFFFFFFu >> sh;
        ki_sw(c, addr & ~3u, (m & ~mask) | ((uint32_t)r[rt] >> sh)); return -1; }
    case 0x2B: ki_sw(c, addr, (uint32_t)r[rt]); return -1;
    case 0x2C: { // sdl (LE)
        uint32_t sh = (7 - (addr & 7)) * 8; uint64_t m = ki_ld(c, addr & ~7u);
        uint64_t mask = ~0ull >> sh;
        ki_sd(c, addr & ~7u, (m & ~mask) | (r[rt] >> sh)); return -1; }
    case 0x2D: { // sdr (LE)
        uint32_t sh = (addr & 7) * 8; uint64_t m = ki_ld(c, addr & ~7u);
        uint64_t mask = sh ? ((1ull << sh) - 1) : 0;
        ki_sd(c, addr & ~7u, (m & mask) | (r[rt] << sh)); return -1; }
    case 0x2E: { // swr (LE)
        uint32_t sh = (addr & 3) * 8; uint32_t m = ki_lw(c, addr & ~3u);
        uint32_t mask = sh ? ((1u << sh) - 1) : 0;
        ki_sw(c, addr & ~3u, (m & mask) | ((uint32_t)r[rt] << sh)); return -1; }
    case 0x2F: return -1;                                                   // cache
    case 0x30: W(rt, S32(ki_lw(c, addr))); c->ll_bit = 1; return -1;        // ll
    case 0x31: set_fw(c, rt, ki_lw(c, addr)); return -1;                    // lwc1
    case 0x34: W(rt, ki_ld(c, addr)); c->ll_bit = 1; return -1;             // lld
    case 0x35: set_fl(c, rt, ki_ld(c, addr)); return -1;                    // ldc1
    case 0x37: W(rt, ki_ld(c, addr)); return -1;                            // ld
    case 0x38: if (c->ll_bit) ki_sw(c, addr, (uint32_t)r[rt]); W(rt, c->ll_bit); return -1;   // sc
    case 0x39: ki_sw(c, addr, get_fw(c, rt)); return -1;                    // swc1
    case 0x3C: if (c->ll_bit) ki_sd(c, addr, r[rt]); W(rt, c->ll_bit); return -1;            // scd
    case 0x3D: ki_sd(c, addr, get_fl(c, rt)); return -1;                    // sdc1
    case 0x3F: ki_sd(c, addr, r[rt]); return -1;                            // sd
    default: return EXC_RI;
    }
}

void ki_exec_simple(KiCpu* c, uint32_t op, uint32_t pc) {
    int exc = exec_simple(c, op, pc);
    if (exc >= 0) ki_rec_exception(c, (uint32_t)exc, pc);
}

// ------------------------------------------------------------------ puntos de poll
// Variante del intérprete: la interrupción se toma "nativamente" (cambia pc al vector).
static void interp_poll(KiCpu* c) {
    if (c->slice <= 0) machine_run_events(c);
    if (irq_pending(c)) take_exception(c, EXC_INT, c->pc, false);
}

static void run_nested_until_eret(KiCpu* c);

void ki_poll(KiCpu* c, uint32_t resume_pc) {
    c->pc = resume_pc;
    if (c->slice <= 0) machine_run_events(c);
    if (!irq_pending(c)) return;
    take_exception(c, EXC_INT, resume_pc, false);
    run_nested_until_eret(c);
    if (c->pc != resume_pc) throw KiRedirect{};   // el handler cambió de contexto
}

void ki_rec_exception(KiCpu* c, uint32_t code, uint32_t pc) {
    take_exception(c, code, pc, false);
    run_nested_until_eret(c);
    if (c->pc != pc + 4) {
        if (c->pc == pc) {   // el handler no avanzó EPC: evitamos un bucle infinito
            fprintf(stderr, "[cpu] excepción %u en %08x retorna a sí misma\n", code, pc);
        }
        throw KiRedirect{};
    }
}

// ------------------------------------------------------------------ bucle del intérprete
enum StopKind { STOP_NEVER, STOP_RETURN, STOP_ERET };

static inline uint32_t fetch(KiCpu* c, uint32_t pc) {
    uint32_t pa = ki_pa(pc);
    if (uint8_t* p = ki_ram_ptr(pa)) { uint32_t v; memcpy(&v, p, 4); return v; }
    (void)c;
    return ki_bus_read(pa, 4);
}

// Aplica un salto ya resuelto (después del delay slot).
extern void (*g_ki_call_hook)(uint32_t target);

static void apply_jump(KiCpu* c, uint32_t target, bool poll, bool call, bool is_j) {
    if (call && g_ki_call_hook) g_ki_call_hook(target);
    if (call || is_j) {
        if (const KiRecEntry* f = rec_lookup(target)) {
            ++g_stat_rec_calls;
            c->pc = target;
            f->fn(c);            // devuelve con c->pc = dirección de retorno (o EPC tras eret anidado)
            return;
        }
    }
    c->pc = target;
    if (poll) interp_poll(c);
}

// Ejecuta una instrucción en c->pc.
// Histograma de opcodes (variable de entorno KI_OPSTATS=1) para depurar semántica
#include <unordered_map>
std::unordered_map<uint32_t, uint64_t> g_opstats, g_pcstats;
bool g_opstats_on = false;
static inline uint32_t op_key(uint32_t op) {
    switch (OP(op)) {
    case 0x00: return op & 0xFC00003Fu;
    case 0x01: return op & 0xFC1F0000u;
    case 0x10: return op & 0xFFE0F83Fu;      // conserva rd (registro COP0)
    case 0x11: return op & 0xFFE0003Fu;
    case 0x2F: return op & 0xFC1F0000u;      // conserva la operación de cache
    default: return op & 0xFC000000u;
    }
}
void ki_opstats_dump() {
    std::vector<std::pair<uint64_t, uint32_t>> v;
    for (auto& kv : g_opstats) v.push_back({kv.second, kv.first});
    std::sort(v.rbegin(), v.rend());
    for (auto& e : v) fprintf(stderr, "[ops] %12llu  %08x  %s\n", (unsigned long long)e.first, e.second, disasm(0, e.second).c_str());
    v.clear();
    for (auto& kv : g_pcstats) v.push_back({kv.second, kv.first});
    std::sort(v.rbegin(), v.rend());
    for (size_t i = 0; i < v.size() && i < 120; ++i) {
        uint32_t w = 0;
        if (uint8_t* p = ki_ram_ptr(ki_pa(v[i].second))) memcpy(&w, p, 4); else w = ki_bus_read(ki_pa(v[i].second), 4);
        fprintf(stderr, "[pc] %12llu  %08x  %s\n", (unsigned long long)v[i].first, v[i].second, disasm(v[i].second, w).c_str());
    }
}

// ------------------------------------------------------------------ salto de bucles ociosos
// Bucles cortos que sólo esperan un evento (leen Cause o RAM, sin escribir memoria): se saltan
// las vueltas que faltan hasta el próximo evento. Es exacto: Cause y la RAM sólo cambian en
// los puntos de poll, y los contadores "addiu rX, rX, k" se avanzan k*N.
struct IdleInfo { uint32_t w_target, w_branch; int8_t ok; };
static std::unordered_map<uint32_t, IdleInfo> g_idle_cache;   // pc del salto -> análisis
bool g_idle_skip = true;

static bool idle_pattern(uint32_t target, uint32_t bpc) {
    uint32_t len = (bpc + 8 - target) / 4;
    if (target > bpc || len > 10) return false;
    bool polls = false;
    uint32_t written = 0, counters = 0, reads = 0;
    uint32_t bop = fetch(nullptr, bpc);
    reads |= (1u << RS(bop)) | (1u << RT(bop));        // registros que decide el salto
    for (uint32_t a = target; a <= bpc + 4; a += 4) {
        uint32_t op = fetch(nullptr, a);
        if (a == bpc) continue;
        if (op == 0) continue;
        uint32_t o = OP(op);
        if (o == 0x10 && RS(op) == 0 && RD(op) == CP0_CAUSE) { polls = true; written |= 1u << RT(op); continue; }
        if (o == 0x23 || o == 0x24 || o == 0x25 || o == 0x20 || o == 0x21) {
            polls = true; written |= 1u << RT(op); reads |= 1u << RS(op); continue;
        }
        if (o == 0x0C || o == 0x0D || o == 0x0B || o == 0x0A) { written |= 1u << RT(op); reads |= 1u << RS(op); continue; }
        if (o == 0x09 && RS(op) == RT(op)) { counters |= 1u << RT(op); continue; }
        return false;
    }
    counters &= ~1u;
    if (counters & (written | reads)) return false;   // un contador que decide la salida no se puede saltar
    return polls;
}

static void idle_skip(KiCpu* c, uint32_t target, uint32_t bpc) {
    if (!g_idle_skip || c->slice <= 0) return;
    uint32_t wt = fetch(c, target), wb = fetch(c, bpc);
    auto it = g_idle_cache.find(bpc);
    if (it == g_idle_cache.end() || it->second.w_target != wt || it->second.w_branch != wb)
        it = g_idle_cache.insert_or_assign(bpc, IdleInfo{wt, wb, (int8_t)(idle_pattern(target, bpc) ? 1 : 0)}).first;
    if (!it->second.ok) return;
    int64_t len = (int64_t)(bpc + 8 - target) / 4;
    int64_t n = c->slice / len;
    if (n <= 0) return;
    for (uint32_t a = target; a <= bpc + 4; a += 4) {
        uint32_t op = fetch(c, a);
        if (a != bpc && OP(op) == 0x09 && RS(op) == RT(op) && RT(op))
            c->r[RT(op)] = S32((uint32_t)c->r[RT(op)] + (uint32_t)((int64_t)IMMS(op) * n));
    }
    c->slice -= n * len;
}

static void step(KiCpu* c) {
    const uint32_t pc = c->pc;
    const uint32_t op = fetch(c, pc);
    const bool in_delay = c->branch_pending;
    const uint32_t tgt = c->branch_target;
    const bool poll = c->branch_poll, call = c->branch_call, first_taken = c->branch_taken;
    // Semántica MAME para saltos en delay slot: si el primer salto se tomó, el segundo se
    // calcula relativo al destino del primero (la ROM de Rare usa "bne x; beq x").
    const uint32_t base = (in_delay && first_taken) ? tgt : pc + 4;
    c->branch_pending = 0;
    c->slice -= 1;

    uint64_t* r = c->r;
    const Flow f = classify(op);
    if (g_opstats_on) { ++g_opstats[op_key(op)]; ++g_pcstats[pc]; }
    bool taken = false, skip_delay = false;
    uint32_t target = 0;
    bool is_call = false, is_j = false;

    switch (f) {
    case Flow::None: {
        int exc = exec_simple(c, op, pc);
        if (exc >= 0) { take_exception(c, (uint32_t)exc, pc, in_delay); return; }
        break;
    }
    case Flow::Syscall: take_exception(c, EXC_SYS, pc, in_delay); return;
    case Flow::Break:   take_exception(c, EXC_BP, pc, in_delay); return;
    case Flow::Eret:    ki_eret(c); return;
    case Flow::Invalid: take_exception(c, EXC_RI, pc, in_delay); return;
    case Flow::Jump:     target = jump_target(base - 4, op); taken = true; is_j = true; break;
    case Flow::JumpLink: target = jump_target(base - 4, op); taken = true; is_call = true; r[31] = S32(base + 4); break;
    case Flow::JumpReg:  target = (uint32_t)r[RS(op)]; taken = true; is_j = (RS(op) != 31); break;
    case Flow::JumpLinkReg: target = (uint32_t)r[RS(op)]; taken = true; is_call = true; if (RD(op)) r[RD(op)] = S32(base + 4); break;
    default: { // branches condicionales
        target = branch_target(base - 4, op);
        int64_t a = (int64_t)r[RS(op)], b = (int64_t)r[RT(op)];
        bool cond = false;
        switch (OP(op)) {
        case 0x04: case 0x14: cond = a == b; break;
        case 0x05: case 0x15: cond = a != b; break;
        case 0x06: case 0x16: cond = a <= 0; break;
        case 0x07: case 0x17: cond = a > 0; break;
        case 0x01:
            cond = (RT(op) & 1) ? a >= 0 : a < 0;
            if (RT(op) & 0x10) r[31] = S32(base + 4);
            break;
        case 0x11: cond = ki_fpu_cond(c) == ((RT(op) & 1) != 0); break;
        }
        if (cond) taken = true;
        else if (is_likely(f)) skip_delay = true;
        break;
    }
    }

    if (f == Flow::None) {
        if (in_delay) apply_jump(c, tgt, poll, call, !call && poll);   // fin del delay slot
        else c->pc = pc + 4;
        return;
    }
    // Instrucción de salto. Si estaba en el delay slot de un salto tomado, seguimos en el destino
    // de ese primer salto (que hace de delay slot de este segundo salto).
    if (skip_delay) { c->pc = base + 4; c->branch_taken = 0; return; }
    c->pc = base;
    c->branch_pending = 1;
    c->branch_taken = taken;
    if (taken) {
        c->branch_target = target;
        c->branch_call = is_call;
        // poll: llamadas, saltos hacia atrás, y j/jr que caen en una entrada registrada
        bool backward = target <= pc;
        bool entry = is_j && ki_is_rec_entry(target);
        c->branch_poll = is_call || backward || entry;
        if (backward && !is_call && !in_delay) idle_skip(c, target, pc);
        if (!is_call && entry) c->branch_call = 0;
    } else {
        c->branch_target = base + 4;
        c->branch_call = 0;
        c->branch_poll = 0;
    }
}

static void interp_loop(KiCpu* c, StopKind kind, uint32_t ret, uint32_t sp0) {
    for (;;) {
        if (kind != STOP_NEVER && c->eret_pending) {
            if (kind == STOP_ERET) c->eret_pending = 0;
            return;
        }
        if (kind == STOP_RETURN && !c->branch_pending && c->pc == ret && (uint32_t)c->r[29] >= sp0) return;
        step(c);
    }
}

static void run_nested_until_eret(KiCpu* c) {
    ++c->nest_depth;
    interp_loop(c, STOP_ERET, 0, 0);
    --c->nest_depth;
}

void ki_interp_until_return(KiCpu* c, uint32_t target, uint32_t ret, uint32_t sp0) {
    // salto de cola a una función recompilada (p. ej. jr t9): llamarla directamente
    if (const KiRecEntry* f = rec_lookup(target)) {
        ++g_stat_rec_calls;
        c->pc = target;
        f->fn(c);
        if (c->eret_pending || (c->pc == ret && (uint32_t)c->r[29] >= sp0)) return;
        target = c->pc;
    }
    ++g_stat_interp_calls;
    c->pc = target;
    c->branch_pending = 0;
    interp_loop(c, STOP_RETURN, ret, sp0);
}

void ki_call(KiCpu* c, uint32_t target) {
    if (g_ki_call_hook) g_ki_call_hook(target);
    if (const KiRecEntry* f = rec_lookup(target)) {
        ++g_stat_rec_calls;
        c->pc = target;
        f->fn(c);
        return;
    }
    uint32_t ret = (uint32_t)c->r[31], sp0 = (uint32_t)c->r[29];
    c->pc = target;
    interp_poll(c);                      // regla de poll en la entrada de función
    if (c->pc != target) {               // se tomó una interrupción nativamente: servirla anidada
        ++c->nest_depth;
        interp_loop(c, STOP_ERET, 0, 0);
        --c->nest_depth;
        if (c->pc != target) throw KiRedirect{};
    }
    ++g_stat_interp_calls;
    c->branch_pending = 0;
    interp_loop(c, STOP_RETURN, ret, sp0);
}

// Bucle principal: corre para siempre; KiRedirect vuelve aquí y sigue interpretando.
void ki_run(KiCpu* c) {
    for (;;) {
        try {
            interp_loop(c, STOP_NEVER, 0, 0);
        } catch (const KiRedirect&) {
            c->nest_depth = 0;
            c->eret_pending = 0;
        }
    }
}

void ki_cpu_reset(KiCpu* c) {
    memset(c->r, 0, sizeof c->r);
    c->hi = c->lo = 0;
    c->pc = 0xBFC00000u;
    c->branch_pending = 0;
    c->ll_bit = 0;
    memset(c->fpr, 0, sizeof c->fpr);
    c->fcr31 = 0;
    memset(c->cp0, 0, sizeof c->cp0);
    c->cp0[CP0_STATUS] = SR_BEV | SR_ERL;
    c->cp0[CP0_PRID] = 0x2020;                          // R4600
    c->cp0[CP0_CONFIG] = (2u << 9) | (2u << 6) | (1u << 5) | (1u << 4) | 3u; // 16K I/D, líneas de 32B, LE
    c->cp0[CP0_WIRED] = 0;
    c->nest_depth = 0;
    c->eret_pending = 0;
    c->count_offset = 0;
    memset(c->tlb, 0, sizeof c->tlb);
    ki_tlb_rebuild(c);
}
