// dcs.h — placa de sonido Midway DCS "2K" (ADSP-2105 @ 10 MHz, 2K de SRAM externa, 8 ROMs).
//
// Emulación LLE: núcleo ADSP-2105 propio + la placa (banco de ROM, latches con la CPU principal,
// temporizador interno y autobuffer del SPORT1 hacia el DAC). La semántica sigue a MAME
// (src/devices/cpu/adsp2100 y src/mame/shared/dcs.cpp, BSD-3-Clause, Aaron Giles).
//
// Tiempo: la DCS lleva su propio contador de ciclos (10 MHz). La máquina la adelanta hasta el
// ciclo actual de la CPU principal (100 MHz / 10) antes de cada acceso de E/S y al final de cada
// línea, así que todo es determinista y entra en los savestates.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

class Dcs {
public:
    // Carga las 8 ROMs en la región de 16 MB con el entrelazado de MAME (ROM_LOAD16_BYTE,
    // ROMREGION_ERASEFF: el byte alto de cada palabra queda en 0xFF).
    bool load_roms(const std::vector<std::string>& paths, std::string* err);
    bool has_roms() const { return !rom_.empty(); }
    const std::vector<uint8_t>& rom() const { return rom_; }

    void power_on();                          // estado de encendido (boot desde el banco 0)
    void run_until(uint64_t adsp_cycle);      // ejecuta el ADSP hasta ese ciclo (10 MHz)

    // Interfaz con la CPU principal (kinst.cpp)
    void reset_w(int state);                  // 0 = mantener en reset, 1 = correr
    void data_w(uint16_t v);
    uint16_t control_r() const;               // bit 11 = latch de entrada vacío, bit 10 = salida vacía

    // Sin ROMs: modo stub (consume los comandos al instante)
    void set_status_high(bool v) { stub_status_high_ = v; }
    uint32_t commands_seen() const { return st_.commands; }

    // Audio generado (mono, 16 bits) a sample_rate() Hz.
    size_t pull_samples(int16_t* out, size_t max);
    size_t samples_available() const { return out_.size(); }
    double sample_rate() const { return st_.sample_rate > 0 ? st_.sample_rate : 31250.0; }
    void set_audio_capture(bool on) { capture_audio_ = on; if (!on) out_.clear(); }
    uint64_t cycles() const { return st_.cycles; }
    uint32_t debug_prog(uint32_t a) const { return prog_read(a); }

    void save(FILE* f) const;
    bool load(FILE* f);
    static size_t state_bytes();          // lo que save() escribe
    void save_to(std::vector<uint8_t>& v) const { v.resize(sizeof st_); memcpy(v.data(), &st_, sizeof st_); }
    void load_from(const std::vector<uint8_t>& v) {
        if (v.size() != sizeof st_) return;
        memcpy(&st_, v.data(), sizeof st_);
        loop_snap_.jpc = ~0u;
    }

private:
    // ---------------------------------------------------------------- núcleo ADSP-2105
    struct Core {                             // registros duplicados (banco primario/secundario)
        uint16_t ax0, ax1, ay0, ay1, ar, af;
        uint16_t mx0, mx1, my0, my1, mf;
        uint16_t si, se, sb;
        uint32_t sr;
        uint64_t mr;                          // mr0 | mr1<<16 | mr2<<32 (como el union de MAME)
    };
    struct State {
        // ADSP
        Core core, alt;
        uint32_t pc, ppc, loop, loop_cond, cntr;
        uint32_t astat, sstat, mstat, mstat_prev, astat_clear;
        uint32_t idle;
        uint32_t i[8], l[8], lmask[8], base[8];
        int32_t m[8];
        uint32_t px;
        uint32_t loop_stack[4], cntr_stack[4], pc_stack[16];
        uint16_t stat_stack[4][3];
        int32_t pc_sp, cntr_sp, stat_sp, loop_sp;
        uint32_t flagout, fl0, fl1, fl2;
        uint32_t imask, icntl, ifc;
        uint8_t irq_state[10], irq_latch[10];
        // memoria
        uint32_t iprog[0x400];                // RAM interna de programa (24 bits)
        uint32_t eram[0x800];                 // SRAM externa compartida programa/datos (24 bits)
        uint16_t idata[0x200];                // RAM interna de datos 0x3800-0x39FF
        uint16_t ctrl[32];                    // registros de control 0x3FE0-0x3FFF
        // placa
        uint32_t bank;
        uint16_t latch_control, input_data, output_data;
        uint16_t progflags;
        uint8_t in_reset;
        // autobuffer SPORT1 -> DAC
        int32_t ireg, size, incs, ireg_base;
        uint64_t sample_cycles_x256;          // ciclos ADSP por muestra (x256, para 31.25 kHz exacto)
        uint64_t next_pump, pump_period_x256, pump_acc;
        double sample_rate;
        // temporizador interno
        uint32_t timer_enable, timer_scale, timer_period, timer_start_count, timers_fired;
        uint64_t timer_start_cycles, next_timer;
        // tiempo
        uint64_t cycles;
        uint32_t commands;
    };

    void core_reset();
    void dcs_reset();
    void boot();
    void exec_one();
    void check_irqs();
    bool generate_irq(int which, int indx);
    void set_irq(int line, bool state);
    void pulse_irq(int line);
    void update_mstat();
    bool cond(uint32_t c);

    int32_t rreg0(int r) const;
    void wreg0(int r, int32_t v);
    int32_t rreg1(int r) const;
    void wreg1(int r, int32_t v);
    int32_t rreg2(int r) const;
    void wreg2(int r, int32_t v);
    int32_t rreg3(int r);
    void wreg3(int r, int32_t v);
    uint16_t alu_x(int x) const;
    uint16_t alu_y(int y) const;
    uint16_t mac_x(int x) const;
    uint16_t mac_y(int y) const;
    uint16_t shf_x(int x) const;
    void alu_op(uint32_t op, bool to_af);
    void mac_op(uint32_t op, bool to_mf);
    void shift_op(uint32_t op, int8_t sc);

    void pc_push();
    void pc_push_val(uint32_t v);
    uint32_t pc_pop_val();
    void cntr_push();
    void cntr_pop();
    void loop_push(uint32_t v);
    void loop_pop();
    void stat_push();
    void stat_pop();
    void update_i(int w) { st_.base[w] = st_.i[w] & st_.lmask[w]; }
    void update_l(int w) { st_.lmask[w] = mask_table(st_.l[w] & 0x3fff); st_.base[w] = st_.i[w] & st_.lmask[w]; }
    static uint32_t mask_table(uint32_t l);
    void dag_modify(uint32_t ireg, uint32_t mreg);
    uint16_t dread_dag1(uint32_t op);
    void dwrite_dag1(uint32_t op, uint16_t v);
    uint16_t dread_dag2(uint32_t op);
    void dwrite_dag2(uint32_t op, uint16_t v);
    uint16_t pread_dag2(uint32_t op);
    void pwrite_dag2(uint32_t op, int32_t v);

    // buses
    uint32_t prog_read(uint32_t a) const;
    void prog_write(uint32_t a, uint32_t v);
    uint16_t data_read(uint32_t a);
    void data_write(uint32_t a, uint16_t v);
    uint16_t ctrl_read(uint32_t idx);
    void ctrl_write(uint32_t idx, uint16_t v);
    uint16_t rom_word(uint32_t w) const { return rom16_[w & 0x7fffff]; }

    // periféricos
    void sport_tx(int port);
    void audio_off();
    void pump();
    void timer_enable_changed(bool on);
    void reset_timer();
    void update_timer_count();
    void timer_fire();

    State st_{};
    std::vector<uint8_t> rom_;                // 16 MB tal como los carga MAME
    std::vector<uint16_t> rom16_;             // la misma región vista como palabras LE
    std::vector<int16_t> out_;
    bool capture_audio_ = true;
    bool stub_status_high_ = true;
    bool busy_loop_ = false;
    struct LoopSnap {
        uint32_t jpc = ~0u, target = ~0u;
        bool pure = false;
        Core core{};
        uint32_t astat = 0, mstat = 0, imask = 0, i[8] = {};
        uint64_t cycles = 0;
    } loop_snap_;
    bool loop_is_pure(uint32_t from, uint32_t to) const;
    void loop_check(uint32_t jpc);
};
