// ki_recomp.cpp — recompilador estático MIPS III (R4600LE) -> C++ para Killer Instinct.
//
// Entrada: una captura del runtime (capture/ram1.bin, ram2.bin, rom.bin, entries.txt), es decir,
// la memoria DESPUÉS de que la ROM de arranque cargó el juego desde el disco duro, y la lista de
// destinos de llamada que el intérprete vio ejecutarse.
// Salida: generated/ki1_rec_NNN.cpp (funciones) + generated/ki1_rec_table.cpp (tabla de despacho).
//
// Uso: ki_recomp --capture capture --out generated [--extra config/entries_extra.txt]
//                [--include-rom] [--per-file 400]
#include "../common/mips.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace mips;
namespace fs = std::filesystem;

// ------------------------------------------------------------------ imagen de memoria
struct Image {
    std::vector<uint8_t> ram1, ram2, rom;
    bool include_rom = false;
    static uint32_t pa(uint32_t va) { return va & 0x1FFFFFFFu; }
    bool valid(uint32_t va) const {
        uint32_t p = pa(va);
        if (va & 3) return false;
        if (p - 0x08000000u < ram2.size()) return true;
        if (p < ram1.size()) return true;
        if (include_rom && p - 0x1FC00000u < rom.size()) return true;
        return false;
    }
    uint32_t word(uint32_t va) const {
        uint32_t p = pa(va), v = 0;
        if (p - 0x08000000u < ram2.size()) memcpy(&v, &ram2[p - 0x08000000u], 4);
        else if (p < ram1.size()) memcpy(&v, &ram1[p], 4);
        else if (p - 0x1FC00000u < rom.size()) memcpy(&v, &rom[p - 0x1FC00000u], 4);
        return v;
    }
};

static bool read_file(const fs::path& p, std::vector<uint8_t>& out) {
    FILE* f = fopen(p.string().c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    out.resize((size_t)n);
    size_t got = fread(out.data(), 1, out.size(), f);
    fclose(f);
    return got == out.size();
}

static void read_entries(const fs::path& p, std::set<uint32_t>& out) {
    FILE* f = fopen(p.string().c_str(), "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == ';') continue;
        unsigned v;
        if (sscanf(line, "%x", &v) == 1) {
            if ((v & 0xE0000000u) == 0) v |= 0x80000000u;   // direcciones físicas -> kseg0
            out.insert(v);
        }
    }
    fclose(f);
}

// ------------------------------------------------------------------ análisis de funciones
struct JumpTable { uint32_t jr_addr; std::vector<uint32_t> targets; };

struct Function {
    uint32_t entry = 0;
    std::set<uint32_t> insns;        // direcciones virtuales incluidas (con delay slots)
    std::set<uint32_t> labels;       // destinos de salto internos
    std::set<uint32_t> delay_slots;  // direcciones que son delay slot de un salto
    std::set<uint32_t> calls;        // destinos jal
    std::set<uint32_t> escapes;      // saltos fuera de la región conocida
    std::map<uint32_t, JumpTable> tables;
    std::set<uint32_t> dynamic_jr;   // jr calculados sin tabla (p. ej. Duff's device en el dibujante de sprites)
    bool ok = true;
    std::string why;
};

static const size_t kMaxInsns = 60000;

// Busca el patrón de switch de gcc: lui rB,hi / addu rB,rB,rI / lw rX,lo(rB) / jr rX
static bool detect_jump_table(const Image& img, const std::set<uint32_t>& known, uint32_t jr_addr, uint32_t jr_op,
                              JumpTable* out) {
    uint32_t rx = RS(jr_op);
    int lw_base = -1; int32_t lo = 0; uint32_t at = 0;
    for (uint32_t a = jr_addr - 4, n = 0; n < 12 && known.count(a); a -= 4, ++n) {
        uint32_t op = img.word(a);
        if (OP(op) == 0x23 && RT(op) == rx) { lw_base = (int)RS(op); lo = IMMS(op); at = a; break; }
    }
    if (lw_base < 0) return false;
    int32_t hi = -1; uint32_t limit = 0;
    for (uint32_t a = at - 4, n = 0; n < 16 && known.count(a); a -= 4, ++n) {
        uint32_t op = img.word(a);
        if (OP(op) == 0x0F && RT(op) == (uint32_t)lw_base && hi < 0) hi = (int32_t)IMMU(op);
        if (OP(op) == 0x0B && limit == 0) limit = IMMU(op);          // sltiu rT, rI, N
    }
    if (hi < 0) return false;
    uint32_t table = ((uint32_t)hi << 16) + (uint32_t)lo;
    uint32_t max = limit ? limit : 256;
    for (uint32_t i = 0; i < max; ++i) {
        if (!img.valid(table + i * 4)) break;
        uint32_t t = img.word(table + i * 4);
        if (!img.valid(t) || (t & 0xF0000000u) != (jr_addr & 0xF0000000u)) { if (limit) return false; break; }
        if (!limit && (t > jr_addr + 0x10000 || t + 0x10000 < jr_addr)) break;
        out->targets.push_back(t);
    }
    out->jr_addr = jr_addr;
    return !out->targets.empty();
}

static Function analyze(const Image& img, uint32_t entry, const std::set<uint32_t>& seeds) {
    Function f;
    f.entry = entry;
    std::vector<uint32_t> work{entry};
    f.labels.insert(entry);
    auto add = [&](uint32_t a) { if (!f.insns.count(a)) work.push_back(a); };
    while (!work.empty()) {
        uint32_t a = work.back(); work.pop_back();
        if (f.insns.count(a)) continue;
        if (!img.valid(a)) { f.escapes.insert(a); continue; }
        if (f.insns.size() > kMaxInsns) { f.ok = false; f.why = "demasiado grande"; return f; }
        f.insns.insert(a);
        uint32_t op = img.word(a);
        Flow fl = classify(op);
        if (has_delay_slot(fl)) {
            if (!img.valid(a + 4)) { f.ok = false; f.why = "delay slot fuera de memoria"; return f; }
            f.insns.insert(a + 4);
            f.delay_slots.insert(a + 4);
        }
        switch (fl) {
        case Flow::None: add(a + 4); break;
        case Flow::Syscall: case Flow::Break: add(a + 4); break;
        case Flow::Eret: break;
        case Flow::Invalid: break;
        case Flow::Branch: case Flow::BranchLikely: case Flow::BranchLink: case Flow::BranchLinkLikely: {
            uint32_t t = branch_target(a, op);
            if (img.valid(t)) { f.labels.insert(t); add(t); } else f.escapes.insert(t);
            f.labels.insert(a + 8); add(a + 8);
            break;
        }
        case Flow::Jump: {
            uint32_t t = jump_target(a, op);
            bool tail = seeds.count(t) && t != entry;
            if (!tail && img.valid(t)) { f.labels.insert(t); add(t); }
            break;
        }
        case Flow::JumpLink: f.calls.insert(jump_target(a, op)); f.labels.insert(a + 8); add(a + 8); break;
        case Flow::JumpLinkReg: f.labels.insert(a + 8); add(a + 8); break;
        case Flow::JumpReg:
            if (RS(op) != 31) {
                JumpTable jt;
                if (detect_jump_table(img, f.insns, a, op, &jt)) {
                    for (uint32_t t : jt.targets) { f.labels.insert(t); add(t); }
                    f.tables[a] = jt;
                } else {
                    f.dynamic_jr.insert(a);
                }
            }
            break;
        }
    }
    // un delay slot que también es destino de salto necesita que la instrucción siguiente tenga etiqueta
    for (uint32_t d : f.delay_slots) if (f.labels.count(d)) f.labels.insert(d + 4);
    return f;
}

// ------------------------------------------------------------------ emisión
class Out {
public:
    std::string s;
    void p(const char* fmt, ...) {
        va_list ap, ap2;
        va_start(ap, fmt);
        va_copy(ap2, ap);
        int n = vsnprintf(nullptr, 0, fmt, ap);
        va_end(ap);
        if (n > 0) {
            size_t old = s.size();
            s.resize(old + (size_t)n + 1);
            vsnprintf(&s[old], (size_t)n + 1, fmt, ap2);
            s.resize(old + (size_t)n);
        }
        va_end(ap2);
    }
};

#define R(n) "c->r[" #n "]"

static void emit_simple(Out& o, uint32_t op, uint32_t a) {
    const uint32_t rs = RS(op), rt = RT(op), rd = RD(op), sa = SA(op);
    const int32_t si = IMMS(op);
    const uint32_t ui = IMMU(op);
    char addr[64];
    snprintf(addr, sizeof addr, "(U32(c->r[%u]) + 0x%xu)", rs, (uint32_t)si);
    auto fallback = [&]() { o.p("    ki_exec_simple(c, 0x%08xu, 0x%08xu);\n", op, a); };
    if (op == 0) return;   // nop
    switch (OP(op)) {
    case 0x00:
        if (rd == 0) {
            switch (FUNCT(op)) {   // destino r0: sin efecto salvo hi/lo
            case 0x00: case 0x02: case 0x03: case 0x04: case 0x06: case 0x07: case 0x0F:
            case 0x10: case 0x12: case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25:
            case 0x26: case 0x27: case 0x2A: case 0x2B: return;
            default: break;
            }
        }
        switch (FUNCT(op)) {
        case 0x00: o.p("    c->r[%u] = S32(U32(c->r[%u]) << %u);\n", rd, rt, sa); return;
        case 0x02: o.p("    c->r[%u] = S32(U32(c->r[%u]) >> %u);\n", rd, rt, sa); return;
        case 0x03: o.p("    c->r[%u] = S32((int32_t)U32(c->r[%u]) >> %u);\n", rd, rt, sa); return;
        case 0x04: o.p("    c->r[%u] = S32(U32(c->r[%u]) << (c->r[%u] & 31));\n", rd, rt, rs); return;
        case 0x06: o.p("    c->r[%u] = S32(U32(c->r[%u]) >> (c->r[%u] & 31));\n", rd, rt, rs); return;
        case 0x07: o.p("    c->r[%u] = S32((int32_t)U32(c->r[%u]) >> (c->r[%u] & 31));\n", rd, rt, rs); return;
        case 0x10: o.p("    c->r[%u] = c->hi;\n", rd); return;
        case 0x11: o.p("    c->hi = c->r[%u];\n", rs); return;
        case 0x12: o.p("    c->r[%u] = c->lo;\n", rd); return;
        case 0x13: o.p("    c->lo = c->r[%u];\n", rs); return;
        case 0x18: o.p("    { int64_t p_ = (int64_t)(int32_t)U32(c->r[%u]) * (int64_t)(int32_t)U32(c->r[%u]); "
                       "c->lo = S32((uint32_t)p_); c->hi = S32((uint32_t)((uint64_t)p_ >> 32)); }\n", rs, rt); return;
        case 0x19: o.p("    { uint64_t p_ = (uint64_t)U32(c->r[%u]) * (uint64_t)U32(c->r[%u]); "
                       "c->lo = S32((uint32_t)p_); c->hi = S32((uint32_t)(p_ >> 32)); }\n", rs, rt); return;
        case 0x20: case 0x21: o.p("    c->r[%u] = S32(U32(c->r[%u]) + U32(c->r[%u]));\n", rd, rs, rt); return;
        case 0x22: case 0x23: o.p("    c->r[%u] = S32(U32(c->r[%u]) - U32(c->r[%u]));\n", rd, rs, rt); return;
        case 0x24: o.p("    c->r[%u] = c->r[%u] & c->r[%u];\n", rd, rs, rt); return;
        case 0x25: o.p("    c->r[%u] = c->r[%u] | c->r[%u];\n", rd, rs, rt); return;
        case 0x26: o.p("    c->r[%u] = c->r[%u] ^ c->r[%u];\n", rd, rs, rt); return;
        case 0x27: o.p("    c->r[%u] = ~(c->r[%u] | c->r[%u]);\n", rd, rs, rt); return;
        case 0x2A: o.p("    c->r[%u] = (int64_t)c->r[%u] < (int64_t)c->r[%u];\n", rd, rs, rt); return;
        case 0x2B: o.p("    c->r[%u] = c->r[%u] < c->r[%u];\n", rd, rs, rt); return;
        default: fallback(); return;
        }
    case 0x08: case 0x09:
        if (rt) o.p("    c->r[%u] = S32(U32(c->r[%u]) + 0x%xu);\n", rt, rs, (uint32_t)si); return;
    case 0x0A: if (rt) o.p("    c->r[%u] = (int64_t)c->r[%u] < (int64_t)%d;\n", rt, rs, si); return;
    case 0x0B: if (rt) o.p("    c->r[%u] = c->r[%u] < (uint64_t)(int64_t)%d;\n", rt, rs, si); return;
    case 0x0C: if (rt) o.p("    c->r[%u] = c->r[%u] & 0x%xu;\n", rt, rs, ui); return;
    case 0x0D: if (rt) o.p("    c->r[%u] = c->r[%u] | 0x%xu;\n", rt, rs, ui); return;
    case 0x0E: if (rt) o.p("    c->r[%u] = c->r[%u] ^ 0x%xu;\n", rt, rs, ui); return;
    case 0x0F: if (rt) o.p("    c->r[%u] = S32(0x%08xu);\n", rt, ui << 16); return;
    case 0x20:
        if (rt) o.p("    c->r[%u] = (uint64_t)(int64_t)(int8_t)ki_lbu(c, %s);\n", rt, addr);
        else o.p("    (void)ki_lbu(c, %s);\n", addr);
        return;
    case 0x21:
        if (rt) o.p("    c->r[%u] = (uint64_t)(int64_t)(int16_t)ki_lhu(c, %s);\n", rt, addr);
        else o.p("    (void)ki_lhu(c, %s);\n", addr);
        return;
    case 0x23:
        if (rt) o.p("    c->r[%u] = S32(ki_lw(c, %s));\n", rt, addr);
        else o.p("    (void)ki_lw(c, %s);\n", addr);
        return;
    case 0x24:
        if (rt) o.p("    c->r[%u] = ki_lbu(c, %s);\n", rt, addr); else o.p("    (void)ki_lbu(c, %s);\n", addr);
        return;
    case 0x25:
        if (rt) o.p("    c->r[%u] = ki_lhu(c, %s);\n", rt, addr); else o.p("    (void)ki_lhu(c, %s);\n", addr);
        return;
    case 0x27:
        if (rt) o.p("    c->r[%u] = ki_lw(c, %s);\n", rt, addr); else o.p("    (void)ki_lw(c, %s);\n", addr);
        return;
    case 0x28: o.p("    ki_sb(c, %s, (uint8_t)c->r[%u]);\n", addr, rt); return;
    case 0x29: o.p("    ki_sh(c, %s, (uint16_t)c->r[%u]);\n", addr, rt); return;
    case 0x2B: o.p("    ki_sw(c, %s, (uint32_t)c->r[%u]);\n", addr, rt); return;
    case 0x2F: return;   // cache
    default: fallback(); return;
    }
}

static std::string cond_expr(uint32_t op) {
    char b[160];
    uint32_t rs = RS(op), rt = RT(op);
    switch (OP(op)) {
    case 0x04: case 0x14:
        if (rs == rt) return "true";
        snprintf(b, sizeof b, "c->r[%u] == c->r[%u]", rs, rt); return b;
    case 0x05: case 0x15: snprintf(b, sizeof b, "c->r[%u] != c->r[%u]", rs, rt); return b;
    case 0x06: case 0x16: snprintf(b, sizeof b, "(int64_t)c->r[%u] <= 0", rs); return b;
    case 0x07: case 0x17: snprintf(b, sizeof b, "(int64_t)c->r[%u] > 0", rs); return b;
    case 0x01: snprintf(b, sizeof b, (rt & 1) ? "(int64_t)c->r[%u] >= 0" : "(int64_t)c->r[%u] < 0", rs); return b;
    case 0x11: return (rt & 1) ? "ki_fpu_cond(c)" : "!ki_fpu_cond(c)";
    }
    return "false";
}

struct Stats { size_t funcs = 0, insns = 0, tables = 0, escapes = 0, skipped = 0, fallbacks = 0; };

static void emit_goto(Out& o, const Function& f, uint32_t from, uint32_t t, const char* indent) {
    if (f.insns.count(t)) {
        if (t <= from) o.p("%sPOLL(c, 0x%08xu);\n", indent, t);
        o.p("%sgoto L_%08x;\n", indent, t);
    } else {
        o.p("%sc->pc = 0x%08xu; ki_interp_until_return(c, 0x%08xu, ra0, sp0); return;\n", indent, t, t);
    }
}

static void emit_function(Out& o, const Image& img, const Function& f, const std::set<uint32_t>& seeds, Stats& st) {
    std::vector<uint32_t> order(f.insns.begin(), f.insns.end());
    // líderes de bloque: entrada, etiquetas, y la instrucción tras cada salto+delay
    std::set<uint32_t> leaders(f.labels.begin(), f.labels.end());
    // con jr calculados, cualquier instrucción puede ser destino: todas son etiqueta y bloque de 1
    const bool all_labels = !f.dynamic_jr.empty() && f.insns.size() <= 8000;
    if (all_labels) for (uint32_t a : f.insns) if (!f.delay_slots.count(a)) leaders.insert(a);
    leaders.insert(f.entry);
    for (uint32_t a : order) {
        Flow fl = classify(img.word(a));
        if (f.delay_slots.count(a) && !f.labels.count(a)) continue;
        if (has_delay_slot(fl)) leaders.insert(a + 8);
        if (fl == Flow::Syscall || fl == Flow::Break) leaders.insert(a + 4);
    }
    auto block_len = [&](uint32_t a) {
        uint32_t n = 0;
        for (uint32_t x = a; f.insns.count(x); x += 4) { if (x != a && leaders.count(x)) break; ++n; }
        return n;
    };

    o.p("void f_%08x(KiCpu* c) {\n", f.entry);
    o.p("    const uint32_t ra0 = U32(c->r[31]), sp0 = U32(c->r[29]); (void)ra0; (void)sp0;\n");
    o.p("    POLL(c, 0x%08xu);\n", f.entry);
    o.p("    goto L_%08x;\n", f.entry);

    std::set<uint32_t> consumed;
    for (size_t i = 0; i < order.size(); ++i) {
        uint32_t a = order[i];
        if (consumed.count(a)) continue;
        bool is_label = f.labels.count(a) != 0;
        if (f.delay_slots.count(a) && !is_label) continue;   // ya emitido con su salto
        uint32_t op = img.word(a);
        if (is_label || leaders.count(a)) o.p("L_%08x:;\n", a);
        if (leaders.count(a)) o.p("    c->slice -= %u;\n", block_len(a));
        o.p("    // %08x: %s\n", a, disasm(a, op).c_str());
        Flow fl = classify(op);
        uint32_t d = a + 4, dop = img.word(d);
        if (has_delay_slot(fl)) {
            Flow df = classify(dop);
            if (has_delay_slot(df) || df == Flow::Eret || df == Flow::Syscall || df == Flow::Break) {
                // salto dentro de delay slot (Rare: "bne x; beq x"): lo resuelve el intérprete con
                // la semántica exacta de MAME hasta que la función retorne
                o.p("    // salto en delay slot: se delega al intérprete\n");
                o.p("    c->pc = 0x%08xu; ki_interp_until_return(c, 0x%08xu, ra0, sp0); return;\n", a, a);
                ++st.fallbacks;
                consumed.insert(d);
                if (f.labels.count(d)) {
                    o.p("L_%08x:;\n", d);
                    o.p("    c->pc = 0x%08xu; ki_interp_until_return(c, 0x%08xu, ra0, sp0); return;\n", d, d);
                }
                continue;
            }
        }
        auto emit_delay = [&](const char* ind) {
            if (has_delay_slot(classify(dop)) || classify(dop) == Flow::Eret || classify(dop) == Flow::Syscall) {
                o.p("%s// AVISO: control de flujo en delay slot (%08x), ejecutado como instrucción simple\n", ind, d);
                ++st.fallbacks;
            }
            o.p("%s// %08x: %s (delay)\n", ind, d, disasm(d, dop).c_str());
            Out tmp; emit_simple(tmp, dop, d);
            o.s += tmp.s;
        };
        switch (fl) {
        case Flow::None:
            emit_simple(o, op, a);
            break;
        case Flow::Syscall:
            o.p("    ki_rec_exception(c, %u, 0x%08xu);\n", 8u, a); break;
        case Flow::Break:
            o.p("    ki_rec_exception(c, %u, 0x%08xu);\n", 9u, a); break;
        case Flow::Eret:
            o.p("    ki_eret(c); return;\n"); break;
        case Flow::Invalid:
            o.p("    ki_exec_simple(c, 0x%08xu, 0x%08xu);\n", op, a); break;
        case Flow::Branch: case Flow::BranchLink: {
            uint32_t t = branch_target(a, op);
            o.p("    { const bool t_ = %s;\n", cond_expr(op).c_str());
            if (fl == Flow::BranchLink) o.p("    c->r[31] = S32(0x%08xu);\n", a + 8);
            emit_delay("    ");
            o.p("    if (t_) {\n");
            emit_goto(o, f, a, t, "        ");
            o.p("    } }\n");
            break;
        }
        case Flow::BranchLikely: case Flow::BranchLinkLikely: {
            uint32_t t = branch_target(a, op);
            o.p("    { const bool t_ = %s;\n", cond_expr(op).c_str());
            if (fl == Flow::BranchLinkLikely) o.p("    c->r[31] = S32(0x%08xu);\n", a + 8);
            o.p("    if (t_) {\n");
            emit_delay("        ");
            emit_goto(o, f, a, t, "        ");
            o.p("    } else { c->slice += 1; } }\n");
            break;
        }
        case Flow::Jump: {
            uint32_t t = jump_target(a, op);
            emit_delay("    ");
            if (f.insns.count(t) && !(seeds.count(t) && t != f.entry)) emit_goto(o, f, a, t, "    ");
            else o.p("    ki_call(c, 0x%08xu); return;   // salto de cola\n", t);
            break;
        }
        case Flow::JumpLink: {
            uint32_t t = jump_target(a, op);
            o.p("    c->r[31] = S32(0x%08xu);\n", a + 8);
            emit_delay("    ");
            o.p("    ki_call(c, 0x%08xu);\n", t);
            o.p("    if (c->pc != 0x%08xu) { if (c->eret_pending) return; throw KiRedirect{}; }\n", a + 8);
            break;
        }
        case Flow::JumpLinkReg: {
            o.p("    { const uint32_t tg_ = U32(c->r[%u]);\n", RS(op));
            if (RD(op)) o.p("    c->r[%u] = S32(0x%08xu);\n", RD(op), a + 8);
            emit_delay("    ");
            o.p("    ki_call(c, tg_);\n");
            o.p("    if (c->pc != 0x%08xu) { if (c->eret_pending) return; throw KiRedirect{}; } }\n", a + 8);
            break;
        }
        case Flow::JumpReg: {
            o.p("    { const uint32_t tg_ = U32(c->r[%u]);\n", RS(op));
            emit_delay("    ");
            if (RS(op) == 31) {
                o.p("    c->pc = tg_; return; }\n");
            } else {
                auto it = f.tables.find(a);
                if (it != f.tables.end()) {
                    ++st.tables;
                    o.p("    switch (tg_) {\n");
                    std::set<uint32_t> uniq(it->second.targets.begin(), it->second.targets.end());
                    for (uint32_t t : uniq) {
                        o.p("    case 0x%08xu:\n", t);
                        emit_goto(o, f, a, t, "        ");
                    }
                    o.p("    default: break;\n    }\n");
                } else if (all_labels) {
                    // destino desconocido: puede ser cualquier instrucción de la función
                    ++st.tables;
                    o.p("    switch (tg_) {\n");
                    for (uint32_t t : leaders) {
                        if (!f.insns.count(t)) continue;
                        o.p("    case 0x%08xu:", t);
                        if (t <= a) o.p(" POLL(c, 0x%08xu);", t);
                        o.p(" goto L_%08x;\n", t);
                    }
                    o.p("    default: break;\n    }\n");
                }
                o.p("    c->pc = tg_; ki_interp_until_return(c, tg_, ra0, sp0); return; }\n");
            }
            break;
        }
        }
        if (has_delay_slot(fl)) {
            consumed.insert(d);
            if (f.labels.count(d)) {
                // destino que cae en el delay slot: se emite aparte y continúa en a+8
                o.p("    goto L_%08x;\n", d + 4);
                o.p("L_%08x:;\n", d);
                o.p("    c->slice -= %u;\n", block_len(d));
                Out tmp; emit_simple(tmp, dop, d); o.s += tmp.s;
                if (f.insns.count(d + 4)) o.p("    goto L_%08x;\n", d + 4);
                else o.p("    c->pc = 0x%08xu; ki_interp_until_return(c, 0x%08xu, ra0, sp0); return;\n", d + 4, d + 4);
            }
        }
        // ¿termina sin sucesor dentro de la función? (no debería pasar: el análisis añade los sucesores)
        uint32_t next = a + (has_delay_slot(fl) ? 8 : 4);
        bool falls = fl == Flow::None || fl == Flow::Syscall || fl == Flow::Break || fl == Flow::Branch ||
                     fl == Flow::BranchLink || fl == Flow::BranchLikely || fl == Flow::BranchLinkLikely ||
                     fl == Flow::JumpLink || fl == Flow::JumpLinkReg || fl == Flow::Invalid;
        if (falls && !f.insns.count(next)) {
            o.p("    c->pc = 0x%08xu; ki_interp_until_return(c, 0x%08xu, ra0, sp0); return;\n", next, next);
            ++st.escapes;
        } else if (falls && i + 1 < order.size()) {
            // si la siguiente instrucción emitida no es 'next', saltar explícitamente
            size_t j = i + 1;
            while (j < order.size() && (consumed.count(order[j]) || (f.delay_slots.count(order[j]) && !f.labels.count(order[j])))) ++j;
            if (j >= order.size() || order[j] != next) o.p("    goto L_%08x;\n", next);
        } else if (falls) {
            o.p("    goto L_%08x;\n", next);
        }
    }
    o.p("    return;\n}\n\n");
    st.insns += f.insns.size();
}

// ------------------------------------------------------------------ main
int main(int argc, char** argv) {
    fs::path capture = "capture", out = "generated", extra;
    bool include_rom = false;
    size_t per_file = 400;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--capture") capture = next();
        else if (a == "--out") out = next();
        else if (a == "--extra") extra = next();
        else if (a == "--include-rom") include_rom = true;
        else if (a == "--per-file") per_file = (size_t)atoi(next().c_str());
        else { fprintf(stderr, "uso: ki_recomp --capture <dir> --out <dir> [--extra <txt>] [--include-rom] [--per-file N]\n"); return 1; }
    }
    Image img;
    img.include_rom = include_rom;
    if (!read_file(capture / "ram1.bin", img.ram1) || !read_file(capture / "ram2.bin", img.ram2) ||
        !read_file(capture / "rom.bin", img.rom)) {
        fprintf(stderr, "Falta la captura en %s (corre: ki1 --interp --capture, juega un rato y sal con Esc)\n",
                capture.string().c_str());
        return 1;
    }
    std::set<uint32_t> seeds;
    read_entries(capture / "entries.txt", seeds);
    if (!extra.empty()) read_entries(extra, seeds);
    // vector general de excepciones si el juego instaló uno en RAM
    if (img.word(0x80000180u) != 0) seeds.insert(0x80000180u);
    for (auto it = seeds.begin(); it != seeds.end();) {
        if (!img.valid(*it) || img.word(*it) == 0xFFFFFFFFu) it = seeds.erase(it); else ++it;
    }
    if (seeds.empty()) { fprintf(stderr, "No hay entradas de función válidas.\n"); return 1; }

    // punto fijo: los jal estáticos descubren más funciones
    for (int round = 0; round < 32; ++round) {
        size_t before = seeds.size();
        std::set<uint32_t> add;
        for (uint32_t e : seeds) {
            Function f = analyze(img, e, seeds);
            for (uint32_t c : f.calls) if (img.valid(c) && !seeds.count(c)) add.insert(c);
        }
        seeds.insert(add.begin(), add.end());
        fprintf(stderr, "[recomp] ronda %d: %zu funciones\n", round, seeds.size());
        if (seeds.size() == before) break;
    }

    // deduplicar por dirección física (kseg0/kseg1 del mismo código)
    std::map<uint32_t, uint32_t> by_pa;
    for (uint32_t e : seeds) by_pa.emplace(Image::pa(e), e);

    fs::create_directories(out);
    for (auto& e : fs::directory_iterator(out)) {
        std::string n = e.path().filename().string();
        if (n.rfind("ki1_rec_", 0) == 0) fs::remove(e.path());
    }

    Stats st;
    std::vector<Function> funcs;
    for (auto& kv : by_pa) {
        Function f = analyze(img, kv.second, seeds);
        if (!f.ok) { fprintf(stderr, "[recomp] omitida %08x: %s\n", kv.second, f.why.c_str()); ++st.skipped; continue; }
        funcs.push_back(std::move(f));
    }

    std::vector<std::string> names;
    Out tab;
    tab.p("// Generado por ki_recomp — NO EDITAR. Contiene código del juego: no subir al repositorio.\n");
    tab.p("#include \"ki_cpu.h\"\n\n");
    for (auto& f : funcs) tab.p("void f_%08x(KiCpu*);\n", f.entry);
    std::vector<uint32_t> words;
    Out entries;
    for (auto& f : funcs) {
        uint32_t start = *f.insns.begin(), end = *f.insns.rbegin() + 4;
        entries.p("    {0x%08xu, 0x%08xu, 0x%08xu, %zuu, f_%08x},\n", Image::pa(f.entry), Image::pa(start), Image::pa(end),
                  words.size(), f.entry);
        for (uint32_t a = start; a < end; a += 4) words.push_back(img.word(a));
    }
    tab.p("\nconst KiRecEntry ki_rec_table[] = {\n%s};\n", entries.s.c_str());
    tab.p("const uint32_t ki_rec_count = %zuu;\n", funcs.size());
    tab.p("const char* ki_rec_source = \"%zu funciones, captura %s\";\n", funcs.size(), capture.filename().string().c_str());
    tab.p("const uint32_t ki_rec_words[] = {\n");
    for (size_t i = 0; i < words.size(); ++i) tab.p("0x%08x,%s", words[i], (i % 8 == 7) ? "\n" : "");
    tab.p("0};\n");
    FILE* tf = fopen((out / "ki1_rec_table.cpp").string().c_str(), "w");
    if (!tf) { fprintf(stderr, "no se pudo escribir en %s\n", out.string().c_str()); return 1; }
    fputs(tab.s.c_str(), tf);
    fclose(tf);

    size_t file_idx = 0;
    for (size_t i = 0; i < funcs.size(); i += per_file) {
        Out o;
        o.p("// Generado por ki_recomp — NO EDITAR. Contiene código del juego: no subir al repositorio.\n");
        o.p("#include \"ki_cpu.h\"\n\n");
        for (size_t k = i; k < std::min(funcs.size(), i + per_file); ++k) emit_function(o, img, funcs[k], seeds, st);
        char name[64]; snprintf(name, sizeof name, "ki1_rec_%03zu.cpp", file_idx++);
        FILE* f = fopen((out / name).string().c_str(), "w");
        fputs(o.s.c_str(), f);
        fclose(f);
    }
    st.funcs = funcs.size();
    FILE* rep = fopen((out / "ki1_rec_report.txt").string().c_str(), "w");
    if (rep) {
        fprintf(rep, "funciones: %zu\ninstrucciones: %zu\ntablas de salto: %zu\nescapes al intérprete: %zu\n"
                     "omitidas: %zu\navisos delay slot: %zu\narchivos: %zu\n",
                st.funcs, st.insns, st.tables, st.escapes, st.skipped, st.fallbacks, file_idx);
        fclose(rep);
    }
    fprintf(stderr, "[recomp] %zu funciones, %zu instrucciones, %zu tablas de salto, %zu archivos -> %s\n",
            st.funcs, st.insns, st.tables, file_idx, out.string().c_str());
    return 0;
}
