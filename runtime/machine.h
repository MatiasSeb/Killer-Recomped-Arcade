// machine.h — la placa Killer Instinct (Midway/Rare, 1994) sin CPU: RAM, ROM, E/S, IDE, DCS,
// temporización de video y savestates.
#pragma once
#include "ki_cpu.h"
#include "dcs.h"
#include "disk.h"
#include "ide.h"
#include <cstdint>
#include <string>
#include <vector>

// Temporización (MAME: screen.set_raw(50MHz/8, 406, 0, 320, 261, 0, 240) => 58.98 Hz)
constexpr int KI_SCREEN_W = 320;
constexpr int KI_SCREEN_H = 240;
constexpr int KI_LINES = 261;
constexpr int KI_CPU_HZ = 100000000;
constexpr int KI_CYCLES_PER_LINE = 6496;          // 100 MHz / (6.25 MHz / 406)
constexpr double KI_REFRESH_HZ = 6250000.0 / (406.0 * 261.0);
constexpr int KI_DCS_DIVIDER = 10;                // ADSP-2105 a 10 MHz = 100 MHz / 10

// Entradas por frame: TODO lo que el juego puede leer del jugador. Es lo único que viajará
// por la red en el modo online (ver KI1_RECOMP.md, Fase 6).
struct InputFrame {
    uint32_t p1 = 0xFFFFFFFF;   // puerto P1 (activo bajo)
    uint32_t p2 = 0xFFFFFFFF;   // puerto P2 (activo bajo)
    bool test_switch = false;   // DSW bit 15 (activo bajo en el hardware)
};

// Redirect: seguir desde el estado actual por el camino de "reanudar" (igual que tras restaurar).
// Rollback: restaurar la instantánea pedida con request_restore() y reanudar desde ella.
enum class FrameAction { Continue, LoadState, Reset, Quit, Redirect, Rollback };

class MachineHost {
public:
    virtual ~MachineHost() = default;
    // Se llama al empezar el VBLANK con el framebuffer 320x240 en BGR555.
    // El host presenta la imagen, sincroniza a 58.98 Hz y entrega las entradas del próximo frame.
    virtual FrameAction on_vblank(const uint16_t* fb, InputFrame& next_input) = 0;
};

struct MachinePaths {
    std::string rom;                  // U98
    std::string disk;                 // .img / .raw
    std::string disk_overlay;         // saves/ki1_disk.ovl
    std::vector<std::string> dcs;     // U10,U11,U12,U13,U33,U34,U35,U36
};

class Machine {
public:
    bool init(const MachinePaths& p, MachineHost* host, std::string* err);
    void reset();
    void run();                                   // hasta que el host pida salir

    void set_dsw(uint32_t dsw) { dsw_ = dsw; }
    void set_sound_status_high(bool v) { dcs_.set_status_high(v); }
    bool save_state(const std::string& path);
    bool load_state(const std::string& path);
    static bool state_valid(const std::string& path);   // cabecera de savestate de esta versión
    bool flush_disk() { return disk_.flush_overlay(); }  // auditorías y ajustes del juego al archivo
    void request_load(const std::string& path) { pending_load_ = path; }

    // Instantáneas en memoria para el rollback (se toman y restauran sólo dentro de on_vblank).
    struct Snapshot {
        KiCpu cpu{};
        std::vector<uint8_t> ram1, ram2, dcs;
        Ide::State ide{};
        Disk::Overlay overlay;
        uint64_t overlay_gen = ~0ull;
        uint32_t vram_control = 0, sound_reset = 0, sound_control = 0, sound_data = 0, coin_control = 0;
        int line = 0;
        uint64_t frame = ~0ull;
    };
    void snapshot(Snapshot& s) const;
    void restore(const Snapshot& s);
    void request_restore(const Snapshot* s) { pending_restore_ = s; }
    uint32_t dsw() const { return dsw_; }
    uint64_t state_hash() const;                  // RAM + CPU: chequeo de desincronización
    uint64_t content_hash() const;                // ROM + disco (sin zona de operador) + ROMs de sonido + build
    std::vector<uint8_t> operator_blob() const;   // zona de operador (LBA 2-18) tal como la ve el juego
    bool set_operator_blob(const std::vector<uint8_t>& b);   // la impone (overlay en memoria)

    // Instantánea para el recompilador (modo --capture)
    bool dump_capture(const std::string& dir);
    void note_call_target(uint32_t pa);

    const Disk& disk() const { return disk_; }
    Dcs& dcs() { return dcs_; }
    KiCpu cpu{};
    uint64_t frame() const { return frame_; }

    // usados por el bus / planificador
    uint32_t bus_read(uint32_t pa, int size);
    void bus_write(uint32_t pa, uint32_t v, int size);
    void run_events(KiCpu* c);

private:
    uint32_t io_read32(uint32_t pa);
    void io_write32(uint32_t pa, uint32_t v);
    void update_irqs();
    void dcs_sync();                              // adelanta la DCS hasta el ciclo actual
    void vblank();

    std::vector<uint8_t> rom_;
    std::vector<uint8_t> ram1_, ram2_, codeline1_, codeline2_;
    Disk disk_;
    Ide ide_;
    Dcs dcs_;
    MachineHost* host_ = nullptr;
    InputFrame input_;
    uint32_t dsw_ = 0xFFFFFFFF;
    uint32_t vram_control_ = 0, sound_reset_ = 0, sound_control_ = 0, sound_data_ = 0, coin_control_ = 0;
    int line_ = 0;
    uint64_t frame_ = 0;
    uint16_t fb_[KI_SCREEN_W * KI_SCREEN_H];
    std::string pending_load_;
    const Snapshot* pending_restore_ = nullptr;
};

extern Machine* g_machine;

// Implementados en cpu_interp.cpp
void ki_cpu_reset(KiCpu* c);
void ki_run(KiCpu* c);
void ki_rec_init(bool enabled);
void ki_set_irq_line(KiCpu* c, int line, bool state);
void ki_tlb_rebuild(KiCpu* c);
bool ki_is_rec_entry(uint32_t va);
uint64_t ki_rec_stat_rec_calls();
uint64_t ki_rec_stat_interp_calls();
// Implementado en machine.cpp
void machine_run_events(KiCpu* c);
