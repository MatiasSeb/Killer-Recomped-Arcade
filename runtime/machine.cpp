#include "machine.h"
#include "content/opzone.h"
#include "content/fsutil.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <set>

Machine* g_machine = nullptr;
uint8_t* g_ram1 = nullptr;
uint8_t* g_ram2 = nullptr;
uint8_t* g_codeline1 = nullptr;
uint8_t* g_codeline2 = nullptr;

namespace {
std::set<uint32_t> g_call_targets;
bool g_capture_calls = false;
}
void (*g_ki_call_hook)(uint32_t target) = nullptr;
static void capture_hook(uint32_t t) { g_call_targets.insert(t); }   // dirección virtual

uint32_t ki_bus_read(uint32_t pa, int size) { return g_machine->bus_read(pa, size); }
void ki_bus_write(uint32_t pa, uint32_t v, int size) { g_machine->bus_write(pa, v, size); }
void machine_run_events(KiCpu* c) { g_machine->run_events(c); }

static bool read_whole(const std::string& path, std::vector<uint8_t>& out, size_t expect, std::string* err) {
    FILE* f = fopen_u(path_from_utf8(path), "rb");
    if (!f) { if (err) *err = "no se pudo abrir " + path; return false; }
    out.resize(expect);
    size_t n = fread(out.data(), 1, expect, f);
    fclose(f);
    if (n != expect) { if (err) *err = path + ": tamaño inesperado"; return false; }
    return true;
}

bool Machine::init(const MachinePaths& p, MachineHost* host, std::string* err) {
    g_machine = this;
    host_ = host;
    if (!read_whole(p.rom, rom_, KI_ROM_SIZE, err)) return false;
    ram1_.assign(KI_RAM1_SIZE, 0);
    ram2_.assign(KI_RAM2_SIZE, 0);
    codeline1_.assign(KI_RAM1_SIZE / 64, 0);
    codeline2_.assign(KI_RAM2_SIZE / 64, 0);
    g_ram1 = ram1_.data(); g_ram2 = ram2_.data();
    g_codeline1 = codeline1_.data(); g_codeline2 = codeline2_.data();
    if (!disk_.open(p.disk, p.disk_overlay, err)) return false;
    ide_.attach(&disk_);
    if (!p.dcs.empty() && !dcs_.load_roms(p.dcs, err)) return false;
    fprintf(stderr, "[disk] %u sectores, geometría %u/%u/%u, etiqueta: %s\n", disk_.sectors(),
            disk_.geometry().cyls, disk_.geometry().heads, disk_.geometry().spt, disk_.label().c_str());
    reset();
    return true;
}

void Machine::reset() {
    memset(ram1_.data(), 0, ram1_.size());
    memset(ram2_.data(), 0, ram2_.size());
    ki_cpu_reset(&cpu);
    cpu.slice = KI_CYCLES_PER_LINE;
    cpu.cycle_target = KI_CYCLES_PER_LINE;
    cpu.irq_lines = 0;
    ide_.reset();
    dcs_.power_on();
    vram_control_ = sound_reset_ = sound_control_ = sound_data_ = coin_control_ = 0;
    line_ = 0;
    ++g_code_gen;
}

void Machine::note_call_target(uint32_t pa) { g_call_targets.insert(pa); }

// ------------------------------------------------------------------ bus
uint32_t Machine::io_read32(uint32_t pa) {
    if (pa >= 0x10000100u && pa < 0x10000140u) return ide_.cs0_read((int)((pa - 0x10000100u) >> 3));
    if (pa >= 0x10000170u && pa < 0x10000174u) return ide_.cs1_read(6);
    switch (pa & ~3u) {
    case 0x10000080u: return input_.p1;
    case 0x10000088u: return input_.p2;
    case 0x10000090u: // VOLUME: bit 1 = estado DCS (activo alto); el resto activo bajo sin pulsar
        dcs_sync();
        return 0xFFFFFFFDu | ((dcs_.control_r() >> 11) & 1u) << 1;
    case 0x10000098u: return 0xFFFFFFFFu;
    case 0x100000A0u: return input_.test_switch ? (dsw_ & ~0x8000u) : dsw_;
    default: return 0xFFFFFFFFu;   // map.unmap_value_high()
    }
}

void Machine::io_write32(uint32_t pa, uint32_t v) {
    if (pa >= 0x10000100u && pa < 0x10000140u) { ide_.cs0_write((int)((pa - 0x10000100u) >> 3), v); update_irqs(); return; }
    if (pa >= 0x10000170u && pa < 0x10000174u) { ide_.cs1_write(6, v); update_irqs(); return; }
    switch (pa & ~3u) {
    case 0x10000080u: vram_control_ = v; return;
    case 0x10000088u: sound_reset_ = v; dcs_sync(); dcs_.reset_w((int)(v & 1)); return;
    case 0x10000090u: {
        uint32_t prev = sound_control_;
        sound_control_ = v;
        if (!(prev & 2) && (v & 2)) {
            dcs_sync();
            static const bool log = getenv("KI_DCSLOG") != nullptr;
            if (log) fprintf(stderr, "[dcs] frame %llu línea %d: comando %04x (estado %04x)\n", (unsigned long long)frame_, line_, sound_data_ & 0xffff, dcs_.control_r());
            dcs_.data_w((uint16_t)sound_data_);
        }
        return;
    }
    case 0x10000098u: sound_data_ = v; return;
    case 0x100000B0u: coin_control_ = v; return;
    default: {
        static int warned = 0;
        if (warned < 16) { fprintf(stderr, "[bus] escritura sin mapear %08x = %08x\n", pa, v); ++warned; }
        return;
    }
    }
}

uint32_t Machine::bus_read(uint32_t pa, int size) {
    uint32_t v;
    if (pa - KI_ROM_BASE < KI_ROM_SIZE) {
        memcpy(&v, &rom_[(pa - KI_ROM_BASE) & ~3u], 4);
    } else if (pa >= 0x10000000u && pa < 0x10000200u) {
        v = io_read32(pa & ~3u);
        if (pa >= 0x10000100u && pa < 0x10000140u) update_irqs();   // leer status baja la IRQ
        if (size == 4) return v;
    } else {
        static int warned = 0;
        if (warned < 16) { fprintf(stderr, "[bus] lectura sin mapear %08x\n", pa); ++warned; }
        return 0xFFFFFFFFu;
    }
    uint32_t sh = (pa & 3) * 8;
    if (size == 1) return (v >> sh) & 0xFF;
    if (size == 2) return (v >> sh) & 0xFFFF;
    return v;
}

void Machine::bus_write(uint32_t pa, uint32_t v, int size) {
    if (pa >= 0x10000000u && pa < 0x10000200u) {
        if (size < 4) v <<= (pa & 3) * 8;
        io_write32(pa & ~3u, v);
        return;
    }
    if (pa - KI_ROM_BASE < KI_ROM_SIZE) return;
    static int warned = 0;
    if (warned < 16) { fprintf(stderr, "[bus] escritura sin mapear %08x = %08x\n", pa, v); ++warned; }
}

void Machine::dcs_sync() { dcs_.run_until(ki_cycles(&cpu) / KI_DCS_DIVIDER); }

void Machine::update_irqs() { ki_set_irq_line(&cpu, 1, ide_.irq()); }

// ------------------------------------------------------------------ planificador
void Machine::vblank() {
    const uint8_t* base = &ram1_[(vram_control_ & 4) ? 0x58000 : 0x30000];
    for (int y = 0; y < KI_SCREEN_H; ++y) memcpy(&fb_[y * KI_SCREEN_W], base + y * 640, KI_SCREEN_W * 2);
    ++frame_;
    FrameAction a = host_ ? host_->on_vblank(fb_, input_) : FrameAction::Continue;
    switch (a) {
    case FrameAction::Continue: break;
    case FrameAction::Quit: throw KiQuit{};
    case FrameAction::Reset: reset(); throw KiRedirect{};
    case FrameAction::Redirect: throw KiRedirect{};
    case FrameAction::Rollback:
        if (pending_restore_) { const Snapshot* s = pending_restore_; pending_restore_ = nullptr; restore(*s); }
        throw KiRedirect{};
    case FrameAction::LoadState:
        if (!pending_load_.empty()) {
            std::string p = pending_load_;
            pending_load_.clear();
            if (load_state(p)) throw KiRedirect{};
        }
        break;
    }
}

void Machine::run_events(KiCpu* c) {
    while (c->slice <= 0) {
        dcs_.run_until(ki_cycles(c) / KI_DCS_DIVIDER);
        uint32_t count_before = (uint32_t)(ki_cycles(c) / 2 + c->count_offset);
        c->slice += KI_CYCLES_PER_LINE;
        c->cycle_target += KI_CYCLES_PER_LINE;
        uint32_t count_after = (uint32_t)(ki_cycles(c) / 2 + c->count_offset);
        uint32_t cmp = (uint32_t)c->cp0[CP0_COMPARE];
        if ((uint32_t)(cmp - count_before - 1) < (uint32_t)(count_after - count_before)) c->cp0[CP0_CAUSE] |= 0x8000;

        ide_.tick(KI_CYCLES_PER_LINE);
        update_irqs();

        ++line_;
        if (line_ == KI_SCREEN_H) {
            ki_set_irq_line(c, 0, true);   // VBLANK -> línea 0 del R4600
            vblank();
        } else if (line_ >= KI_LINES) {
            line_ = 0;
            ki_set_irq_line(c, 0, false);
        }
    }
}

// ------------------------------------------------------------------ savestates
namespace {
struct StateHeader {
    char magic[8];
    uint32_t version, abi;
    uint32_t cpu_size, ram1_size, ram2_size;
    int32_t line;
    uint64_t frame;
    uint32_t vram_control, sound_reset, sound_control, sound_data, coin_control;
};
}

static size_t state_file_bytes() {
    return sizeof(StateHeader) + sizeof(KiCpu) + KI_RAM1_SIZE + KI_RAM2_SIZE + sizeof(Ide::State) + Dcs::state_bytes();
}

// Se escribe en .tmp y se renombra: un disco lleno o un corte no pisan la partida anterior.
bool Machine::save_state(const std::string& path) {
    const std::string tmp = path + ".tmp";
    FILE* f = fopen_u(path_from_utf8(tmp), "wb");
    if (!f) return false;
    StateHeader h{};
    memcpy(h.magic, "KI1STATE", 8);
    h.version = 2; h.abi = KI_ABI_VERSION;
    h.cpu_size = sizeof(KiCpu); h.ram1_size = KI_RAM1_SIZE; h.ram2_size = KI_RAM2_SIZE;
    h.line = line_; h.frame = frame_;
    h.vram_control = vram_control_; h.sound_reset = sound_reset_; h.sound_control = sound_control_;
    h.sound_data = sound_data_; h.coin_control = coin_control_;
    fwrite(&h, sizeof h, 1, f);
    KiCpu snap = cpu;
    snap.nest_depth = 0; snap.eret_pending = 0;
    fwrite(&snap, sizeof snap, 1, f);
    fwrite(ram1_.data(), 1, ram1_.size(), f);
    fwrite(ram2_.data(), 1, ram2_.size(), f);
    Ide::State is; ide_.save(is); fwrite(&is, sizeof is, 1, f);
    dcs_.save(f);
    bool ok = fflush(f) == 0 && !ferror(f) && (size_t)_ftelli64(f) == state_file_bytes();
    ok = fclose(f) == 0 && ok;
    std::error_code ec;
    if (ok) std::filesystem::rename(path_from_utf8(tmp), path_from_utf8(path), ec);
    if (!ok || ec) { std::filesystem::remove(path_from_utf8(tmp), ec); return false; }
    return true;
}

bool Machine::load_state(const std::string& path) {
    FILE* f = fopen_u(path_from_utf8(path), "rb");
    if (!f) return false;
    StateHeader h{};
    bool ok = fread(&h, sizeof h, 1, f) == 1 && memcmp(h.magic, "KI1STATE", 8) == 0 && h.version == 2 &&
              h.abi == KI_ABI_VERSION && h.cpu_size == sizeof(KiCpu);
    if (ok) {
        // todo se lee aparte y solo se aplica si el archivo está completo (dcs_.load es lo último y
        // tampoco toca nada si falla)
        KiCpu snap{};
        Ide::State is{};
        std::vector<uint8_t> r1(ram1_.size()), r2(ram2_.size());
        ok = fread(&snap, sizeof snap, 1, f) == 1 &&
             fread(r1.data(), 1, r1.size(), f) == r1.size() &&
             fread(r2.data(), 1, r2.size(), f) == r2.size() &&
             fread(&is, sizeof is, 1, f) == 1 && dcs_.load(f);
        if (ok) {
            memcpy(ram1_.data(), r1.data(), r1.size());
            memcpy(ram2_.data(), r2.data(), r2.size());
            cpu = snap;
            ide_.load(is);
            line_ = h.line; frame_ = h.frame;
            vram_control_ = h.vram_control; sound_reset_ = h.sound_reset; sound_control_ = h.sound_control;
            sound_data_ = h.sound_data; coin_control_ = h.coin_control;
            ki_tlb_rebuild(&cpu);
            ++g_code_gen;    // revalidar las funciones recompiladas contra la RAM restaurada
        }
    }
    fclose(f);
    if (!ok) fprintf(stderr, "[state] %s no es un savestate válido para esta versión\n", path.c_str());
    return ok;
}

bool Machine::state_valid(const std::string& path) {
    FILE* f = fopen_u(path_from_utf8(path), "rb");
    if (!f) return false;
    StateHeader h{};
    bool ok = fread(&h, sizeof h, 1, f) == 1 && memcmp(h.magic, "KI1STATE", 8) == 0 && h.version == 2 &&
              h.abi == KI_ABI_VERSION && h.cpu_size == sizeof(KiCpu);
    ok = ok && _fseeki64(f, 0, SEEK_END) == 0 && (size_t)_ftelli64(f) == state_file_bytes();
    fclose(f);
    return ok;
}

// ------------------------------------------------------------------ captura para el recompilador
bool Machine::dump_capture(const std::string& dir) {
    auto dump = [&](const std::string& name, const void* data, size_t n) {
        FILE* f = fopen_u(path_from_utf8((dir + "/" + name)), "wb");
        if (!f) return false;
        fwrite(data, 1, n, f);
        fclose(f);
        return true;
    };
    bool ok = dump("ram1.bin", ram1_.data(), ram1_.size()) && dump("ram2.bin", ram2_.data(), ram2_.size()) &&
              dump("rom.bin", rom_.data(), rom_.size());
    std::set<uint32_t> merged;
    if (FILE* in = fopen_u(path_from_utf8((dir + "/entries.txt")), "r")) {     // acumular entre sesiones
        char line[64];
        while (fgets(line, sizeof line, in)) { unsigned v; if (sscanf(line, "%x", &v) == 1) merged.insert(v); }
        fclose(in);
    }
    merged.insert(g_call_targets.begin(), g_call_targets.end());
    if (FILE* out = fopen_u(path_from_utf8((dir + "/entries.txt")), "w")) {
        fprintf(out, "# destinos de llamada observados (direcciones virtuales) — los lee ki_recomp\n");
        for (uint32_t a : merged) fprintf(out, "%08x\n", a);
        fclose(out);
    } else ok = false;
    fprintf(stderr, "[capture] %zu entradas de función -> %s/entries.txt\n", merged.size(), dir.c_str());
    return ok;
}

void ki_enable_call_capture() { g_capture_calls = true; g_ki_call_hook = capture_hook; }

void Machine::run() {
    try {
        ki_run(&cpu);
    } catch (const KiQuit&) {
    }
    disk_.flush_overlay();
}

// ------------------------------------------------------------------ instantáneas en memoria (rollback)
void Machine::snapshot(Snapshot& s) const {
    s.cpu = cpu;
    s.cpu.nest_depth = 0;                 // igual que al reanudar tras KiRedirect
    s.cpu.eret_pending = 0;
    s.ram1 = ram1_;                       // assign: reutiliza la memoria del vector
    s.ram2 = ram2_;
    ide_.save(s.ide);
    dcs_.save_to(s.dcs);
    if (s.overlay_gen != disk_.overlay_gen()) { s.overlay = disk_.overlay(); s.overlay_gen = disk_.overlay_gen(); }
    s.vram_control = vram_control_; s.sound_reset = sound_reset_; s.sound_control = sound_control_;
    s.sound_data = sound_data_; s.coin_control = coin_control_;
    s.line = line_;
    s.frame = frame_;
}

void Machine::restore(const Snapshot& s) {
    cpu = s.cpu;
    memcpy(ram1_.data(), s.ram1.data(), ram1_.size());
    memcpy(ram2_.data(), s.ram2.data(), ram2_.size());
    ide_.load(s.ide);
    dcs_.load_from(s.dcs);
    disk_.set_overlay(s.overlay, s.overlay_gen);
    vram_control_ = s.vram_control; sound_reset_ = s.sound_reset; sound_control_ = s.sound_control;
    sound_data_ = s.sound_data; coin_control_ = s.coin_control;
    line_ = s.line;
    frame_ = s.frame;
    ki_tlb_rebuild(&cpu);
    ++g_code_gen;
}

uint64_t Machine::state_hash() const {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        size_t i = 0;
        for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, b + i, 8); h = (h ^ w) * 1099511628211ull; }
        for (; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    mix(ram1_.data(), ram1_.size());
    mix(ram2_.data(), ram2_.size());
    mix(cpu.r, sizeof cpu.r);
    mix(&cpu.pc, sizeof cpu.pc);
    return h;
}

uint64_t Machine::content_hash() const {
    // Sin la zona de operador (LBA 2-18): discos legítimos distintos dan la misma huella.
    return content_hash_of(rom_, disk_.raw(), dcs_.rom(), KI_ABI_VERSION, ki_rec_count, ki_rec_source);
}

std::vector<uint8_t> Machine::operator_blob() const { return ::operator_blob(disk_); }
bool Machine::set_operator_blob(const std::vector<uint8_t>& b) { return apply_operator_blob(disk_, b); }
