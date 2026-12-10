// dcs.cpp — Midway DCS 2K: núcleo ADSP-2105 + placa. Ver dcs.h.
// Semántica de instrucciones, banderas, pilas, interrupciones, DAGs y periféricos según MAME
// (adsp2100.cpp / 2100ops.hxx / dcs.cpp, BSD-3-Clause, copyright Aaron Giles).
#include "dcs.h"
#include "content/fsutil.h"
#include <bit>
#include <cstring>
#include <utility>
#include <cstdlib>

namespace {
enum : uint32_t { SSFLAG = 0x80, MVFLAG = 0x40, QFLAG = 0x20, SFLAG = 0x10, CFLAG = 0x08, VFLAG = 0x04, NFLAG = 0x02, ZFLAG = 0x01 };
enum : uint32_t { MSTAT_BANK = 0x01, MSTAT_REVERSE = 0x02, MSTAT_STICKYV = 0x04, MSTAT_SATURATE = 0x08,
                  MSTAT_INTEGER = 0x10, MSTAT_TIMER = 0x20, MSTAT_GOMODE = 0x40 };
enum : uint32_t { PC_EMPTY = 0x01, PC_OVER = 0x02, COUNT_EMPTY = 0x04, COUNT_OVER = 0x08,
                  STATUS_EMPTY = 0x10, STATUS_OVER = 0x20, LOOP_EMPTY = 0x40, LOOP_OVER = 0x80 };
// IRQs del 2101/2105
enum { IRQ0 = 0, IRQ1 = 1, IRQ2 = 2, SPORT0_RX = 3, SPORT0_TX = 4, TIMER = 5 };
// registros de control (índice = dirección - 0x3FE0)
enum { PROG_FLAG_DATA = 5, PROG_FLAG_CONTROL = 6, S1_AUTOBUF = 15, S1_RFSDIV = 16, S1_SCLKDIV = 17,
       S1_CONTROL = 18, TIMER_SCALE = 27, TIMER_COUNT = 28, TIMER_PERIOD = 29, SYSCONTROL = 31 };
constexpr uint16_t LCTRL_OUTPUT_EMPTY = 0x400, LCTRL_INPUT_EMPTY = 0x800;
constexpr uint64_t NEVER = ~0ull;
constexpr uint64_t ADSP_HZ = 10000000;

inline uint32_t bits(uint32_t v, int s, int n) { return (v >> s) & ((1u << n) - 1); }
inline int32_t sext(uint32_t v, int n) { return (int32_t)(v << (32 - n)) >> (32 - n); }

struct CondTable {
    uint8_t t[16][256];
    CondTable() {
        memset(t, 0, sizeof t);
        for (int i = 0; i < 256; ++i) {
            int az = !!(i & ZFLAG), an = !!(i & NFLAG), av = !!(i & VFLAG), ac = !!(i & CFLAG);
            int mv = !!(i & MVFLAG), as = !!(i & SFLAG);
            t[0][i] = az;                 t[1][i] = !az;
            t[2][i] = !((an ^ av) | az);  t[3][i] = (an ^ av) | az;
            t[4][i] = an ^ av;            t[5][i] = !(an ^ av);
            t[6][i] = av;                 t[7][i] = !av;
            t[8][i] = ac;                 t[9][i] = !ac;
            t[10][i] = as;                t[11][i] = !as;
            t[12][i] = mv;                t[13][i] = !mv;
            t[15][i] = 1;
        }
    }
};
const CondTable g_cond;

inline uint16_t mr_field(uint64_t mr, int k) { return (uint16_t)(mr >> (16 * k)); }
inline void mr_set(uint64_t& mr, int k, uint16_t v) { mr = (mr & ~(0xffffull << (16 * k))) | ((uint64_t)v << (16 * k)); }
}

// ================================================================== ROMs / tiempo
bool Dcs::load_roms(const std::vector<std::string>& paths, std::string* err) {
    rom_.assign(0x1000000, 0xFF);
    // MAME: ROM_REGION16_LE(0x1000000, "dcs", ROMREGION_ERASEFF) + ROM_LOAD16_BYTE(uNN, 0x200000*i, 0x80000)
    for (size_t i = 0; i < paths.size() && i < 8; ++i) {
        FILE* f = fopen_u(path_from_utf8(paths[i]), "rb");
        if (!f) { if (err) *err = "no se pudo abrir " + paths[i]; return false; }
        std::vector<uint8_t> b(0x80000);
        size_t n = fread(b.data(), 1, b.size(), f);
        fclose(f);
        if (n != b.size()) { if (err) *err = paths[i] + ": tamaño incorrecto (se esperan 512 KB)"; return false; }
        for (size_t k = 0; k < n; ++k) rom_[0x200000 * i + k * 2] = b[k];
    }
    rom16_.resize(0x800000);
    for (size_t w = 0; w < rom16_.size(); ++w) rom16_[w] = (uint16_t)(rom_[2 * w] | rom_[2 * w + 1] << 8);
    return true;
}

void Dcs::power_on() {
    uint32_t cmds = st_.commands;
    st_ = State{};
    st_.commands = cmds;
    st_.next_pump = st_.next_timer = NEVER;
    st_.timer_scale = 1;
    out_.clear();
    loop_snap_.jpc = ~0u;
    if (!has_roms()) return;
    core_reset();       // device_reset del ADSP
    dcs_reset();        // device_start de la DCS: dcs_reset(0) -> boot del banco 0
}

void Dcs::run_until(uint64_t target) {
    if (!has_roms() || st_.in_reset) { if (target > st_.cycles) st_.cycles = target; return; }
    while (st_.cycles < target) {
        uint64_t ev = target;
        if (st_.next_pump < ev) ev = st_.next_pump;
        if (st_.next_timer < ev) ev = st_.next_timer;
        check_irqs();
        if (st_.cycles < ev) {
            if (st_.idle) {
                st_.cycles = ev;
            } else {
                busy_loop_ = false;
                while (st_.cycles < ev) {
                    exec_one();
                    ++st_.cycles;
                    if (st_.idle || busy_loop_) { st_.cycles = ev; break; }
                    if (st_.next_pump < ev || st_.next_timer < ev) {   // un registro reprogramó un evento
                        ev = st_.next_pump < st_.next_timer ? st_.next_pump : st_.next_timer;
                        if (ev < st_.cycles) ev = st_.cycles;
                    }
                    if (st_.in_reset) break;
                }
            }
        }
        if (st_.in_reset) { st_.cycles = target; return; }
        if (st_.cycles >= st_.next_pump) pump();
        if (st_.cycles >= st_.next_timer) timer_fire();
    }
}

// ================================================================== interfaz con la CPU principal
void Dcs::reset_w(int state) {
    if (!has_roms()) { st_.in_reset = !state; return; }
    if (!state) {
        // MAME: la línea RESET reinicia el núcleo y lo detiene; luego dcs_reset (boot desde el banco 0)
        core_reset();
        dcs_reset();
        st_.in_reset = 1;
    } else {
        st_.in_reset = 0;
    }
}

void Dcs::data_w(uint16_t v) {
    ++st_.commands;
    if (!has_roms()) return;
    set_irq(IRQ2, true);
    st_.latch_control &= ~LCTRL_INPUT_EMPTY;
    st_.input_data = v;
}

uint16_t Dcs::control_r() const {
    if (!has_roms()) return stub_status_high_ ? 0x0800 : 0x0000;
    return st_.latch_control;
}

size_t Dcs::pull_samples(int16_t* out, size_t max) {
    size_t n = out_.size() < max ? out_.size() : max;
    if (n) {
        memcpy(out, out_.data(), n * sizeof(int16_t));
        out_.erase(out_.begin(), out_.begin() + (ptrdiff_t)n);
    }
    return n;
}

void Dcs::save(FILE* f) const {
    uint32_t sz = sizeof(State);
    fwrite(&sz, sizeof sz, 1, f);
    fwrite(&st_, sizeof st_, 1, f);
}

size_t Dcs::state_bytes() { return sizeof(uint32_t) + sizeof(State); }

bool Dcs::load(FILE* f) {
    uint32_t sz = 0;
    if (fread(&sz, sizeof sz, 1, f) != 1 || sz != sizeof(State)) return false;
    State s;
    if (fread(&s, sizeof s, 1, f) != 1) return false;
    st_ = s;
    out_.clear();
    loop_snap_.jpc = ~0u;
    return true;
}

// ================================================================== placa
void Dcs::dcs_reset() {
    st_.bank = 0;
    st_.size = st_.incs = st_.ireg = 0;
    memset(st_.ctrl, 0, sizeof st_.ctrl);
    set_irq(IRQ0, false); set_irq(IRQ1, false); set_irq(IRQ2, false);
    st_.latch_control |= LCTRL_INPUT_EMPTY | LCTRL_OUTPUT_EMPTY;
    boot();
    st_.timer_enable = 0;
    st_.timer_scale = 1;
    st_.next_timer = NEVER;
    audio_off();
}

void Dcs::boot() {
    // rev 1: los primeros 0x1000 bytes (byte bajo de cada palabra) del banco actual
    uint8_t buf[0x1000];
    uint32_t base = (st_.bank * 0x1000u) % 0x800000u;
    for (int i = 0; i < 0x1000; ++i) buf[i] = (uint8_t)rom_word(base + i);
    int pagelen = (buf[3] + 1) * 8;          // load_boot_data
    for (int i = 0; i < pagelen && i < 0x400; ++i)
        st_.iprog[i] = (uint32_t)buf[i * 4] << 16 | (uint32_t)buf[i * 4 + 1] << 8 | buf[i * 4 + 2];
}

uint32_t Dcs::prog_read(uint32_t a) const {
    a &= 0x3fff;
    if (a < 0x400) return st_.iprog[a];
    if (a >= 0x800 && a < 0x2000) return st_.eram[a & 0x7ff];
    return 0;
}

void Dcs::prog_write(uint32_t a, uint32_t v) {
    a &= 0x3fff;
    v &= 0xffffff;
    if (a < 0x400) st_.iprog[a] = v;
    else if (a >= 0x800 && a < 0x2000) st_.eram[a & 0x7ff] = v;
}

uint16_t Dcs::data_read(uint32_t a) {
    a &= 0x3fff;
    if (a < 0x2000) return (uint16_t)(st_.eram[a & 0x7ff] >> 8);              // dcs_dataram_r
    if (a < 0x3000) return rom_word((st_.bank % 0x800u) * 0x1000u + (a - 0x2000));
    if (a < 0x3400) return 0;
    if (a < 0x3800) {                                                          // input_latch_r (auto-ack)
        st_.latch_control |= LCTRL_INPUT_EMPTY;
        set_irq(IRQ2, false);
        return st_.input_data;
    }
    if (a < 0x3a00) return st_.idata[a - 0x3800];
    if (a >= 0x3fe0) return ctrl_read(a - 0x3fe0);
    return 0;
}

void Dcs::data_write(uint32_t a, uint16_t v) {
    a &= 0x3fff;
    if (a < 0x2000) { uint32_t& w = st_.eram[a & 0x7ff]; w = (uint32_t)v << 8 | (w & 0xff); return; }
    if (a < 0x3000) return;
    if (a < 0x3400) { st_.bank = v & 0x7ff; return; }                         // bit 11 = LED
    if (a < 0x3800) { st_.output_data = v; st_.latch_control &= ~LCTRL_OUTPUT_EMPTY; return; }
    if (a < 0x3a00) { st_.idata[a - 0x3800] = v; return; }
    if (a >= 0x3fe0) ctrl_write(a - 0x3fe0, v);
}

uint16_t Dcs::ctrl_read(uint32_t idx) {
    switch (idx) {
    case PROG_FLAG_DATA: {
        uint16_t r = (uint16_t)((st_.ctrl[PROG_FLAG_CONTROL] & st_.ctrl[PROG_FLAG_DATA]) |
                                (st_.progflags & ~st_.ctrl[PROG_FLAG_CONTROL]));
        st_.progflags ^= 0x6;
        return r;
    }
    case 0: return 0xffff;                   // IDMA (sólo 2181)
    case TIMER_COUNT: update_timer_count(); return st_.ctrl[idx];
    default: return st_.ctrl[idx];
    }
}

void Dcs::ctrl_write(uint32_t idx, uint16_t v) {
    st_.ctrl[idx] = v;
    switch (idx) {
    case SYSCONTROL:
        if (v & 0x0200) {                    // reboot
            core_reset();
            boot();
            st_.ctrl[SYSCONTROL] = 0;
        }
        if (!(v & 0x0800)) audio_off();      // SPORT1 apagado
        break;
    case S1_AUTOBUF:
        if (!(v & 0x0002)) audio_off();
        break;
    case TIMER_SCALE: {
        uint32_t d = (v & 0xff) + 1u;
        if (d != st_.timer_scale) { update_timer_count(); st_.timer_scale = d; reset_timer(); }
        break;
    }
    case TIMER_COUNT:
        st_.timer_start_count = v;
        reset_timer();
        break;
    case TIMER_PERIOD:
        if (v != st_.timer_period) { update_timer_count(); st_.timer_period = v; reset_timer(); }
        break;
    }
}

// ---------------------------------------------------------------- SPORT1 autobuffer -> DAC
void Dcs::audio_off() {
    st_.next_pump = NEVER;
    st_.pump_period_x256 = 0;
}

void Dcs::sport_tx(int port) {
    if (port != 1) return;
    if ((st_.ctrl[SYSCONTROL] & 0x0800) && (st_.ctrl[S1_AUTOBUF] & 0x0002)) {
        uint16_t ab = st_.ctrl[S1_AUTOBUF];
        st_.ireg = (ab >> 9) & 7;
        int mreg = ((ab >> 7) & 3) | (st_.ireg & 4);
        uint32_t source = st_.i[st_.ireg];
        st_.incs = (uint16_t)st_.m[mreg];
        st_.size = (uint16_t)st_.l[st_.ireg];
        source &= ~0xfu;
        st_.i[st_.ireg] = source;
        update_i(st_.ireg);
        st_.ireg_base = (int32_t)source;
        // recompute_sample_rate
        if (st_.ctrl[S1_CONTROL] & 0x4000)
            st_.sample_cycles_x256 = 256ull * 2 * (st_.ctrl[S1_SCLKDIV] + 1u) * 16;     // reloj interno
        else
            st_.sample_cycles_x256 = 256ull * ADSP_HZ / 31250;                       // reloj externo 31.25 kHz
        st_.sample_rate = (double)ADSP_HZ * 256.0 / (double)st_.sample_cycles_x256;
        if (st_.incs) {
            st_.pump_period_x256 = st_.sample_cycles_x256 * (uint64_t)st_.size / (2ull * (uint64_t)st_.incs);
            if (st_.pump_period_x256 == 0) st_.pump_period_x256 = 256;
            st_.pump_acc = st_.cycles * 256 + st_.pump_period_x256;
            st_.next_pump = st_.pump_acc >> 8;
        } else {
            audio_off();
        }
        return;
    }
    audio_off();
}

void Dcs::pump() {
    int32_t reg = (int32_t)st_.i[st_.ireg];
    int incs = st_.incs ? st_.incs : 1;
    int count = st_.size / (2 * incs);
    for (int k = 0; k < count; ++k) {
        int16_t s = (int16_t)data_read((uint32_t)reg);
        if (capture_audio_) out_.push_back(s);
        reg += st_.incs;
    }
    if (out_.size() > 400000) out_.erase(out_.begin(), out_.begin() + (ptrdiff_t)(out_.size() - 200000));
    int32_t base = (int32_t)st_.base[st_.ireg];
    if (reg >= base + st_.size) {
        reg = base;
        pulse_irq(IRQ1);
    }
    st_.i[st_.ireg] = (uint32_t)reg & 0x3fff;
    update_i(st_.ireg);
    if (st_.pump_period_x256) {
        st_.pump_acc += st_.pump_period_x256;
        st_.next_pump = st_.pump_acc >> 8;
    } else {
        st_.next_pump = NEVER;
    }
}

// ---------------------------------------------------------------- temporizador interno
void Dcs::timer_enable_changed(bool on) {
    if (on) {
        st_.timer_enable = 1;
        reset_timer();
    } else {
        update_timer_count();
        st_.timer_enable = 0;
        st_.next_timer = NEVER;
    }
}

void Dcs::reset_timer() {
    if (!st_.timer_enable) return;
    st_.timer_start_cycles = st_.cycles;
    st_.timers_fired = 0;
    st_.next_timer = st_.cycles + (uint64_t)st_.timer_scale * (st_.timer_start_count + 1u);
}

void Dcs::update_timer_count() {
    if (!st_.timer_enable) return;
    uint64_t elapsed = (st_.cycles - st_.timer_start_cycles) / st_.timer_scale;
    if (elapsed < st_.timer_start_count + 1ull) {
        st_.timer_start_count -= (uint32_t)elapsed;
    } else {
        elapsed -= st_.timer_start_count + 1ull;
        uint64_t periods = elapsed / (st_.timer_period + 1ull);
        elapsed -= periods * (st_.timer_period + 1ull);
        st_.timer_start_count = st_.timer_period - (uint32_t)elapsed;
    }
    st_.ctrl[TIMER_COUNT] = (uint16_t)st_.timer_start_count;
}

void Dcs::timer_fire() {
    ++st_.timers_fired;
    uint64_t target = st_.timer_start_cycles + (uint64_t)st_.timer_scale *
                      (st_.timer_start_count + 1ull + st_.timers_fired * (uint64_t)(st_.timer_period + 1u));
    if (st_.timer_period > 10 || st_.timer_scale > 1) st_.next_timer = target > st_.cycles ? target : st_.cycles + 1;
    else st_.next_timer = NEVER;
    set_irq(TIMER, true);
    set_irq(TIMER, false);
    check_irqs();
}

// ================================================================== núcleo ADSP-2105
void Dcs::set_irq(int line, bool state) {
    if (state && !st_.irq_state[line]) st_.irq_latch[line] = 1;
    st_.irq_state[line] = state ? 1 : 0;
}

void Dcs::pulse_irq(int line) {
    set_irq(line, true);
    check_irqs();
    set_irq(line, false);
}

void Dcs::core_reset() {
    for (int k = 0; k < 8; ++k) {
        st_.l[k] &= 0x3fff; update_l(k);
        st_.i[k] &= 0x3fff; update_i(k);
    }
    st_.pc = st_.ppc = 0;
    st_.loop = 0xffff;
    st_.loop_cond = 0;
    st_.astat_clear = ~(CFLAG | VFLAG | NFLAG | ZFLAG);
    st_.mstat = 0;
    st_.sstat = 0x55;
    st_.idle = 0;
    update_mstat();
    st_.pc_sp = st_.cntr_sp = st_.stat_sp = st_.loop_sp = 0;
    st_.flagout = st_.fl0 = st_.fl1 = st_.fl2 = 0;
    st_.imask = 0;
    memset(st_.irq_state, 0, sizeof st_.irq_state);
    memset(st_.irq_latch, 0, sizeof st_.irq_latch);
}

void Dcs::update_mstat() {
    if ((st_.mstat ^ st_.mstat_prev) & MSTAT_BANK) std::swap(st_.core, st_.alt);
    if ((st_.mstat ^ st_.mstat_prev) & MSTAT_TIMER) timer_enable_changed((st_.mstat & MSTAT_TIMER) != 0);
    st_.astat_clear = (st_.mstat & MSTAT_STICKYV) ? ~(CFLAG | NFLAG | ZFLAG) : ~(CFLAG | VFLAG | NFLAG | ZFLAG);
    st_.mstat_prev = st_.mstat;
}

bool Dcs::generate_irq(int which, int indx) {
    if (!(st_.imask & (0x20 >> indx))) return false;
    st_.irq_latch[which] = 0;
    loop_snap_.jpc = ~0u;
    pc_push();
    stat_push();
    st_.pc = 0x04 + indx * 4;
    st_.idle = 0;
    if (st_.icntl & 0x10) st_.imask &= ~(0x3fu >> indx);
    else st_.imask &= ~0x3fu;
    return true;
}

void Dcs::check_irqs() {
    uint8_t c;
    c = (st_.icntl & 4) ? st_.irq_latch[IRQ2] : st_.irq_state[IRQ2];
    if (c && generate_irq(IRQ2, 0)) return;
    if (st_.irq_latch[SPORT0_TX] && generate_irq(SPORT0_TX, 1)) return;
    if (st_.irq_latch[SPORT0_RX] && generate_irq(SPORT0_RX, 2)) return;
    c = (st_.icntl & 2) ? st_.irq_latch[IRQ1] : st_.irq_state[IRQ1];
    if (c && generate_irq(IRQ1, 3)) return;
    c = (st_.icntl & 1) ? st_.irq_latch[IRQ0] : st_.irq_state[IRQ0];
    if (c && generate_irq(IRQ0, 4)) return;
    if (st_.irq_latch[TIMER] && generate_irq(TIMER, 5)) return;
}

// ---------------------------------------------------------------- pilas
void Dcs::pc_push() { pc_push_val(st_.pc); }
void Dcs::pc_push_val(uint32_t v) {
    if (st_.pc_sp < 16) { st_.pc_stack[st_.pc_sp++] = v; st_.sstat &= ~PC_EMPTY; }
    else st_.sstat |= PC_OVER;
}
uint32_t Dcs::pc_pop_val() {
    if (st_.pc_sp > 0) { if (--st_.pc_sp == 0) st_.sstat |= PC_EMPTY; }
    return st_.pc_stack[st_.pc_sp];
}
void Dcs::cntr_push() {
    if (st_.cntr_sp < 4) { st_.cntr_stack[st_.cntr_sp++] = st_.cntr; st_.sstat &= ~COUNT_EMPTY; }
    else st_.sstat |= COUNT_OVER;
}
void Dcs::cntr_pop() {
    if (st_.cntr_sp > 0) { if (--st_.cntr_sp == 0) st_.sstat |= COUNT_EMPTY; }
    st_.cntr = st_.cntr_stack[st_.cntr_sp];
}
void Dcs::loop_push(uint32_t v) {
    if (st_.loop_sp < 4) {
        st_.loop_stack[st_.loop_sp++] = v;
        st_.loop = v >> 4;
        st_.loop_cond = v & 15;
        st_.sstat &= ~LOOP_EMPTY;
    } else st_.sstat |= LOOP_OVER;
}
void Dcs::loop_pop() {
    if (st_.loop_sp > 0) {
        if (--st_.loop_sp == 0) { st_.loop = 0xffff; st_.loop_cond = 0; st_.sstat |= LOOP_EMPTY; }
        else { st_.loop = st_.loop_stack[st_.loop_sp - 1] >> 4; st_.loop_cond = st_.loop_stack[st_.loop_sp - 1] & 15; }
    }
}
void Dcs::stat_push() {
    if (st_.stat_sp < 4) {
        st_.stat_stack[st_.stat_sp][0] = (uint16_t)st_.mstat;
        st_.stat_stack[st_.stat_sp][1] = (uint16_t)st_.imask;
        st_.stat_stack[st_.stat_sp][2] = (uint16_t)st_.astat;
        ++st_.stat_sp;
        st_.sstat &= ~STATUS_EMPTY;
    } else st_.sstat |= STATUS_OVER;
}
void Dcs::stat_pop() {
    if (st_.stat_sp > 0) { if (--st_.stat_sp == 0) st_.sstat |= STATUS_EMPTY; }
    st_.mstat = st_.stat_stack[st_.stat_sp][0];
    update_mstat();
    st_.imask = st_.stat_stack[st_.stat_sp][1];
    st_.astat = st_.stat_stack[st_.stat_sp][2];
    check_irqs();
}

bool Dcs::cond(uint32_t c) {
    if (c != 14) return g_cond.t[c][st_.astat & 0xff] != 0;
    if ((int32_t)--st_.cntr > 0) return true;
    cntr_pop();
    return false;
}

// ---------------------------------------------------------------- registros
int32_t Dcs::rreg0(int r) const {
    const Core& k = st_.core;
    switch (r) {
    case 0x0: return (int16_t)k.ax0;  case 0x1: return (int16_t)k.ax1;
    case 0x2: return (int16_t)k.mx0;  case 0x3: return (int16_t)k.mx1;
    case 0x4: return (int16_t)k.ay0;  case 0x5: return (int16_t)k.ay1;
    case 0x6: return (int16_t)k.my0;  case 0x7: return (int16_t)k.my1;
    case 0x8: return (int16_t)k.si;   case 0x9: return (int16_t)k.se;
    case 0xa: return (int16_t)k.ar;
    case 0xb: return (int16_t)mr_field(k.mr, 0);
    case 0xc: return (int16_t)mr_field(k.mr, 1);
    case 0xd: return (int16_t)mr_field(k.mr, 2);
    case 0xe: return (int16_t)(uint16_t)k.sr;
    default:  return (int16_t)(uint16_t)(k.sr >> 16);
    }
}

void Dcs::wreg0(int r, int32_t v) {
    Core& k = st_.core;
    switch (r) {
    case 0x0: k.ax0 = (uint16_t)v; break;  case 0x1: k.ax1 = (uint16_t)v; break;
    case 0x2: k.mx0 = (uint16_t)v; break;  case 0x3: k.mx1 = (uint16_t)v; break;
    case 0x4: k.ay0 = (uint16_t)v; break;  case 0x5: k.ay1 = (uint16_t)v; break;
    case 0x6: k.my0 = (uint16_t)v; break;  case 0x7: k.my1 = (uint16_t)v; break;
    case 0x8: k.si = (uint16_t)v; break;
    case 0x9: k.se = (uint16_t)(int16_t)(int8_t)v; break;
    case 0xa: k.ar = (uint16_t)v; break;
    case 0xb: mr_set(k.mr, 0, (uint16_t)v); break;
    case 0xc: mr_set(k.mr, 1, (uint16_t)v); mr_set(k.mr, 2, (uint16_t)((int16_t)v >> 15)); break;
    case 0xd: mr_set(k.mr, 2, (uint16_t)(int16_t)(int8_t)v); break;
    case 0xe: k.sr = (k.sr & 0xffff0000u) | (uint16_t)v; break;
    default:  k.sr = (k.sr & 0x0000ffffu) | (uint32_t)(uint16_t)v << 16; break;
    }
}

int32_t Dcs::rreg1(int r) const {
    int x = r & 3;
    switch (r >> 2) {
    case 0: return (int32_t)st_.i[x];
    case 1: return st_.m[x];
    default: return (int32_t)st_.l[x];
    }
}
int32_t Dcs::rreg2(int r) const {
    int x = 4 + (r & 3);
    switch (r >> 2) {
    case 0: return (int32_t)st_.i[x];
    case 1: return st_.m[x];
    default: return (int32_t)st_.l[x];
    }
}
void Dcs::wreg1(int r, int32_t v) {
    int x = r & 3;
    switch (r >> 2) {
    case 0: st_.i[x] = (uint32_t)v & 0x3fff; update_i(x); break;
    case 1: st_.m[x] = sext((uint32_t)v, 14); break;
    case 2: st_.l[x] = (uint32_t)v & 0x3fff; update_l(x); break;
    default: break;
    }
}
void Dcs::wreg2(int r, int32_t v) {
    int x = 4 + (r & 3);
    switch (r >> 2) {
    case 0: st_.i[x] = (uint32_t)v & 0x3fff; update_i(x); break;
    case 1: st_.m[x] = sext((uint32_t)v, 14); break;
    case 2: st_.l[x] = (uint32_t)v & 0x3fff; update_l(x); break;
    default: break;
    }
}

int32_t Dcs::rreg3(int r) {
    switch (r) {
    case 0x0: return (int32_t)st_.astat;
    case 0x1: return (int32_t)st_.mstat;
    case 0x2: return (int32_t)st_.sstat;
    case 0x3: return (int32_t)st_.imask;
    case 0x4: return (int32_t)st_.icntl;
    case 0x5: return (int32_t)st_.cntr;
    case 0x6: return (int16_t)st_.core.sb;
    case 0x7: return (int32_t)st_.px;
    case 0xf: return (int32_t)pc_pop_val();
    default:  return 0;          // RX0/RX1 (sin receptor) y registros inválidos
    }
}

void Dcs::wreg3(int r, int32_t v) {
    switch (r) {
    case 0x0: st_.astat = (uint32_t)v & 0xff; break;
    case 0x1: st_.mstat = (uint32_t)v & 0x7f; update_mstat(); break;
    case 0x3: st_.imask = (uint32_t)v & 0x3f; check_irqs(); break;
    case 0x4: st_.icntl = (uint32_t)v & 0x1f; check_irqs(); break;
    case 0x5: cntr_push(); st_.cntr = (uint32_t)v & 0x3fff; break;
    case 0x6: st_.core.sb = (uint16_t)sext((uint32_t)v, 5); break;
    case 0x7: st_.px = (uint32_t)v & 0xff; break;
    case 0x9: sport_tx(0); break;
    case 0xb: sport_tx(1); break;
    case 0xc: {
        uint32_t u = (uint32_t)v;
        st_.ifc = u & 0xffff;
        if (u & (1 << 1)) st_.irq_latch[IRQ0] = 0;
        if (u & (1 << 2)) st_.irq_latch[IRQ1] = 0;
        if (u & (1 << 3)) st_.irq_latch[SPORT0_RX] = 0;
        if (u & (1 << 4)) st_.irq_latch[SPORT0_TX] = 0;
        if (u & (1 << 5)) st_.irq_latch[IRQ2] = 0;
        if (u & (1 << 7)) st_.irq_latch[IRQ0] = 1;
        if (u & (1 << 8)) st_.irq_latch[IRQ1] = 1;
        if (u & (1 << 9)) st_.irq_latch[SPORT0_RX] = 1;
        if (u & (1 << 10)) st_.irq_latch[SPORT0_TX] = 1;
        if (u & (1 << 11)) st_.irq_latch[IRQ2] = 1;
        check_irqs();
        break;
    }
    case 0xd: st_.cntr = (uint32_t)v & 0x3fff; break;
    case 0xf: pc_push_val((uint32_t)v & 0x3fff); break;
    default: break;
    }
}

uint16_t Dcs::alu_x(int x) const {
    const Core& k = st_.core;
    switch (x) {
    case 0: return k.ax0; case 1: return k.ax1; case 2: return k.ar;
    case 3: return mr_field(k.mr, 0); case 4: return mr_field(k.mr, 1); case 5: return mr_field(k.mr, 2);
    case 6: return (uint16_t)k.sr; default: return (uint16_t)(k.sr >> 16);
    }
}
uint16_t Dcs::alu_y(int y) const {
    switch (y) { case 0: return st_.core.ay0; case 1: return st_.core.ay1; case 2: return st_.core.af; default: return 0; }
}
uint16_t Dcs::mac_x(int x) const {
    switch (x) { case 0: return st_.core.mx0; case 1: return st_.core.mx1; default: return alu_x(x); }
}
uint16_t Dcs::mac_y(int y) const {
    switch (y) { case 0: return st_.core.my0; case 1: return st_.core.my1; case 2: return st_.core.mf; default: return 0; }
}
uint16_t Dcs::shf_x(int x) const { return x < 2 ? st_.core.si : alu_x(x); }

// ---------------------------------------------------------------- DAGs
uint32_t Dcs::mask_table(uint32_t i) {
    if (i > 0x2000) return 0x0000;
    if (i > 0x1000) return 0x2000;
    if (i > 0x0800) return 0x3000;
    if (i > 0x0400) return 0x3800;
    if (i > 0x0200) return 0x3c00;
    if (i > 0x0100) return 0x3e00;
    if (i > 0x0080) return 0x3f00;
    if (i > 0x0040) return 0x3f80;
    if (i > 0x0020) return 0x3fc0;
    if (i > 0x0010) return 0x3fe0;
    if (i > 0x0008) return 0x3ff0;
    if (i > 0x0004) return 0x3ff8;
    if (i > 0x0002) return 0x3ffc;
    if (i > 0x0001) return 0x3ffe;
    return 0x3fff;
}

void Dcs::dag_modify(uint32_t ireg, uint32_t mreg) {
    uint32_t base = st_.base[ireg], l = st_.l[ireg];
    uint32_t i = (st_.i[ireg] + (uint32_t)st_.m[mreg]) & 0x3fff;
    if (i < base) i += l;
    else if (i >= base + l) i -= l;
    st_.i[ireg] = i;
}

static inline uint32_t bitrev14(uint32_t i) {
    uint32_t r = 0;
    for (int b = 0; b < 14; ++b) if (i & (1u << b)) r |= 1u << (13 - b);
    return r;
}

uint16_t Dcs::dread_dag1(uint32_t op) {
    uint32_t ireg = bits(op, 2, 2), mreg = bits(op, 0, 2);
    uint32_t i = st_.i[ireg];
    uint16_t r = data_read((st_.mstat & MSTAT_REVERSE) ? bitrev14(i & 0x3fff) : i);
    dag_modify(ireg, mreg);
    return r;
}
void Dcs::dwrite_dag1(uint32_t op, uint16_t v) {
    uint32_t ireg = bits(op, 2, 2), mreg = bits(op, 0, 2);
    uint32_t i = st_.i[ireg];
    data_write((st_.mstat & MSTAT_REVERSE) ? bitrev14(i & 0x3fff) : i, v);
    dag_modify(ireg, mreg);
}
uint16_t Dcs::dread_dag2(uint32_t op) {
    uint32_t ireg = 4 + bits(op, 2, 2), mreg = 4 + bits(op, 0, 2);
    uint16_t r = data_read(st_.i[ireg]);
    dag_modify(ireg, mreg);
    return r;
}
void Dcs::dwrite_dag2(uint32_t op, uint16_t v) {
    uint32_t ireg = 4 + bits(op, 2, 2), mreg = 4 + bits(op, 0, 2);
    data_write(st_.i[ireg], v);
    dag_modify(ireg, mreg);
}
uint16_t Dcs::pread_dag2(uint32_t op) {
    uint32_t ireg = 4 + bits(op, 2, 2), mreg = 4 + bits(op, 0, 2);
    uint32_t r = prog_read(st_.i[ireg]);
    st_.px = r & 0xff;
    dag_modify(ireg, mreg);
    return (uint16_t)(r >> 8);
}
void Dcs::pwrite_dag2(uint32_t op, int32_t v) {
    uint32_t ireg = 4 + bits(op, 2, 2), mreg = 4 + bits(op, 0, 2);
    prog_write(st_.i[ireg], ((uint32_t)v << 8) | st_.px);
    dag_modify(ireg, mreg);
}

// ---------------------------------------------------------------- ALU / MAC / SHIFT
void Dcs::alu_op(uint32_t op, bool to_af) {
    uint32_t& a = st_.astat;
    int32_t xop = 0, yop = 0, res;
    const int xi = (int)bits(op, 8, 3), yi = (int)bits(op, 11, 2);
    auto clr = [&] { a &= st_.astat_clear; };
    auto nz = [&](int32_t r) { clr(); a |= ((uint32_t)r >> 14) & 0x02; a |= ((r & 0xffff) == 0); };
    auto v_ = [&](int32_t s, int32_t d, int32_t r) { a |= ((uint32_t)(s ^ d ^ r ^ (r >> 1)) >> 13) & 0x04; };
    auto nzvc = [&](int32_t s, int32_t d, int32_t r) { nz(r); v_(s, d, r); a |= ((uint32_t)r >> 13) & 0x08; };
    auto nzvc_sub = [&](int32_t s, int32_t d, int32_t r) { nz(r); v_(s, d, r); a |= ((uint32_t)~r >> 13) & 0x08; };
    const int32_t carry = (a & CFLAG) ? 1 : 0;
    switch (bits(op, 13, 4)) {
    case 0x0: res = alu_y(yi); nz(res); break;
    case 0x1: yop = alu_y(yi); res = yop + 1; nz(res); if (yop == 0x7fff) a |= VFLAG; else if (yop == 0xffff) a |= CFLAG; break;
    case 0x2: xop = alu_x(xi); yop = alu_y(yi) + carry; res = xop + yop; nzvc(xop, yop, res); break;
    case 0x3: xop = alu_x(xi); yop = alu_y(yi); res = xop + yop; nzvc(xop, yop, res); break;
    case 0x4: res = alu_y(yi) ^ 0xffff; nz(res); break;
    case 0x5: yop = alu_y(yi); res = -yop; nz(res); if (yop == 0x8000) a |= VFLAG; if (yop == 0) a |= CFLAG; break;
    case 0x6: xop = alu_x(xi); yop = alu_y(yi); res = xop - yop + carry - 1; nzvc_sub(xop, yop, res); break;
    case 0x7: xop = alu_x(xi); yop = alu_y(yi); res = xop - yop; nzvc_sub(xop, yop, res); break;
    case 0x8: yop = alu_y(yi); res = yop - 1; nz(res); if (yop == 0x8000) a |= VFLAG; else if (yop == 0) a |= CFLAG; break;
    case 0x9: xop = alu_x(xi); yop = alu_y(yi); res = yop - xop; nzvc_sub(yop, xop, res); break;
    case 0xa: xop = alu_x(xi); yop = alu_y(yi); res = yop - xop + carry - 1; nzvc_sub(yop, xop, res); break;
    case 0xb: res = alu_x(xi) ^ 0xffff; nz(res); break;
    case 0xc: res = alu_x(xi) & alu_y(yi); nz(res); break;
    case 0xd: res = alu_x(xi) | alu_y(yi); nz(res); break;
    case 0xe: res = alu_x(xi) ^ alu_y(yi); nz(res); break;
    default:
        xop = alu_x(xi);
        res = (xop & 0x8000) ? -xop : xop;
        clr(); a &= ~SFLAG;
        if (xop == 0) a |= ZFLAG;
        if (xop == 0x8000) a |= NFLAG | VFLAG;
        if (xop & 0x8000) a |= SFLAG;
        break;
    }
    if (to_af) { st_.core.af = (uint16_t)res; return; }
    if ((st_.mstat & MSTAT_SATURATE) && (a & VFLAG)) res = (a & CFLAG) ? -32768 : 32767;
    st_.core.ar = (uint16_t)res;
}

void Dcs::mac_op(uint32_t op, bool to_mf) {
    const int shift = (st_.mstat & MSTAT_INTEGER) ? 0 : 1;
    const int xi = (int)bits(op, 8, 3), yi = (int)bits(op, 11, 2);
    const uint32_t f = bits(op, 13, 4);
    if (f == 0) return;
    // signo de cada operando: RND/SS = SS; luego SU, US, UU
    bool xs = true, ys = true;
    switch (f & 3) {
    case 1: if (f >= 4) { xs = true; ys = false; } break;    // 0x5/0x9/0xd = SU
    case 2: if (f >= 4) { xs = false; ys = true; } break;    // 0x6/0xa/0xe = US
    case 3: if (f >= 4) { xs = false; ys = false; } break;   // 0x7/0xb/0xf = UU
    default: break;
    }
    if (f == 0x4 || f == 0x8 || f == 0xc || f <= 3) { xs = true; ys = true; }
    int32_t x = xs ? (int16_t)mac_x(xi) : (int32_t)mac_x(xi);
    int32_t y = ys ? (int16_t)mac_y(yi) : (int32_t)mac_y(yi);
    int32_t temp = (int32_t)(uint32_t)((uint64_t)((int64_t)x * (int64_t)y) << shift);
    const int64_t mr = (int64_t)st_.core.mr;
    int64_t res;
    switch (f) {
    case 0x1: case 0x4: case 0x5: case 0x6: case 0x7: res = (int64_t)temp; break;
    case 0x2: case 0x8: case 0x9: case 0xa: case 0xb: res = mr + (int64_t)temp; break;
    default: res = mr - (int64_t)temp; break;   // 0x3, 0xc-0xf
    }
    if (f <= 3) {                                // redondeo (RND)
        uint32_t t = (uint32_t)temp & 0xffff;
        res += 0x8000;
        if (t == 0x8000) res &= ~(int64_t)0x10000;
    }
    if (to_mf) { st_.core.mf = (uint16_t)((uint32_t)res >> 16); return; }
    uint32_t top = (uint32_t)((uint64_t)res >> 31) & 0x1ff;
    st_.astat &= ~MVFLAG;
    if (top != 0x000 && top != 0x1ff) st_.astat |= MVFLAG;
    st_.core.mr = (uint64_t)res;
}

void Dcs::shift_op(uint32_t op, int8_t sc) {
    const int xi = (int)bits(op, 8, 3);
    uint32_t& a = st_.astat;
    Core& k = st_.core;
    const uint32_t xu = shf_x(xi);
    const int32_t xs = (int16_t)xu;
    uint32_t res = 0;
    const uint32_t f = bits(op, 11, 4);
    auto lsh = [&](uint32_t x) -> uint32_t {
        if (sc > 0) return sc < 32 ? x << sc : 0;
        return sc > -32 ? x >> -sc : 0;
    };
    auto ash = [&](int32_t x) -> uint32_t {
        if (sc > 0) return sc < 32 ? (uint32_t)x << sc : 0;
        return sc > -32 ? (uint32_t)(x >> -sc) : (uint32_t)(x >> 31);
    };
    switch (f) {
    case 0x0: case 0x1: res = lsh(xu << 16); break;
    case 0x2: case 0x3: res = lsh(xu); break;
    case 0x4: case 0x5: res = ash((int32_t)((uint32_t)xs << 16)); break;
    case 0x6: case 0x7: res = ash(xs); break;
    case 0x8: case 0x9: {
        int32_t x = (int32_t)((uint32_t)xs << 16);
        if (sc > 0) {
            x = (int32_t)(((uint32_t)x >> 1) | ((a & CFLAG) << 28));
            int s = sc - 1;
            res = (uint32_t)(s < 32 ? x >> s : x >> 31);
        } else res = sc > -32 ? (uint32_t)x << -sc : 0;
        break;
    }
    case 0xa: case 0xb:
        if (sc > 0) res = sc < 32 ? xu >> sc : 0;
        else res = sc > -32 ? xu << -sc : 0;
        break;
    case 0xc: case 0xd: {
        if (f == 0xd && (a & VFLAG)) {
            k.se = 1;
            if (xs < 0) a &= ~SSFLAG; else a |= SSFLAG;
            return;
        }
        int32_t r;
        if (xs < 0) { a |= SSFLAG; r = std::countl_one((uint32_t)xs) - 16 - 1; }
        else { a &= ~SSFLAG; r = std::countl_zero((uint32_t)xs) - 16 - 1; }
        k.se = (uint16_t)(int16_t)-r;
        return;
    }
    case 0xe:
        if ((int16_t)k.se == -15) {
            int32_t r = std::countl_zero((uint32_t)(((a & SSFLAG) ? ~xs : xs) & 0xffff)) - 1;
            k.se = (uint16_t)(int16_t)-r;
        }
        return;
    default: {   // EXPADJ
        int32_t r = std::countl_zero((uint32_t)(xs < 0 ? ~xs : xs)) - 16 - 1;
        if (r < -(int16_t)k.sb) k.sb = (uint16_t)(int16_t)-r;
        return;
    }
    }
    if (f & 1) k.sr |= res; else k.sr = res;
}

// ---------------------------------------------------------------- ejecución
// Perfil de PCs del ADSP (KI_DCSPROF=1): histograma + volcado de la RAM de programa al salir.
static uint64_t g_dcs_prof[0x4000];
static const Dcs* g_dcs_dbg = nullptr;
static const bool g_dcs_prof_on = getenv("KI_DCSPROF") != nullptr;

// Bucles de espera: un salto hacia atrás sobre un cuerpo corto "puro" (sin memoria ni pilas).
// Si dos pasadas seguidas dejan el estado idéntico, el bucle está en un punto fijo y nada lo
// cambiará hasta el próximo evento (autobuffer, temporizador o comando del host): se salta
// hasta ese evento. Es exacto (mismo audio bit a bit).
bool Dcs::loop_is_pure(uint32_t from, uint32_t to) const {
    for (uint32_t a = from; a <= to; ++a) {
        uint32_t op = prog_read(a), hi = op >> 16;
        if (hi == 0x00) continue;
        if (hi == 0x0d) { uint32_t g = bits(op, 8, 4); if ((g & 3) == 3 || (g >> 2) == 3) return false; continue; }
        if (hi >= 0x18 && hi <= 0x1b) {
            uint32_t t = bits(op, 4, 14);
            if (bits(op, 0, 4) == 14 || t < from || t > to) return false;
            continue;
        }
        if (hi >= 0x20 && hi <= 0x27) continue;
        if (hi == 0x0e || hi == 0x0f) continue;
        if (hi >= 0x30 && hi <= 0x3b) continue;
        if (hi >= 0x40 && hi <= 0x4f) continue;
        return false;
    }
    return true;
}

void Dcs::loop_check(uint32_t jpc) {
    State& s = st_;
    if (s.pc > jpc || jpc - s.pc > 12) return;
    if (s.loop_sp > 0 && s.loop >= s.pc && s.loop <= jpc) return;     // fin de DO UNTIL dentro del cuerpo
    LoopSnap& n = loop_snap_;
    if (n.jpc == jpc && n.target == s.pc && n.pure) {
        if (s.cycles - n.cycles <= 13 &&
            memcmp(&n.core, &s.core, sizeof n.core) == 0 && n.astat == s.astat && n.mstat == s.mstat &&
            memcmp(n.i, s.i, sizeof n.i) == 0 && n.imask == s.imask) {
            busy_loop_ = true;
            return;
        }
    } else {
        n.jpc = jpc;
        n.target = s.pc;
        n.pure = loop_is_pure(s.pc, jpc);
    }
    if (!n.pure) return;
    n.core = s.core; n.astat = s.astat; n.mstat = s.mstat; n.imask = s.imask; n.cycles = s.cycles;
    memcpy(n.i, s.i, sizeof n.i);
}

void Dcs::exec_one() {
    if (g_dcs_prof_on) { ++g_dcs_prof[st_.pc & 0x3fff]; g_dcs_dbg = this; }
    State& s = st_;
    s.ppc = s.pc;
    const uint32_t op = prog_read(s.pc);
    if (s.pc != s.loop) {
        ++s.pc;
    } else if (cond(s.loop_cond)) {
        s.pc = s.pc_sp > 0 ? s.pc_stack[s.pc_sp - 1] : s.pc_stack[0];
    } else {
        loop_pop();
        pc_pop_val();
        ++s.pc;
    }

    uint32_t temp;
    const uint32_t hi = op >> 16;
    switch (hi) {
    case 0x00: break;
    case 0x01: break;                                   // IO (sólo 218x)
    case 0x02:
        if (op & 0x8000) { s.idle = 1; }
        else if (cond(bits(op, 0, 4))) {
            if (op & (1 << 5)) s.flagout = 0;
            if (op & (1 << 4)) s.flagout ^= 1;
            if (op & (1 << 7)) s.fl0 = 0;
            if (op & (1 << 6)) s.fl0 ^= 1;
            if (op & (1 << 9)) s.fl1 = 0;
            if (op & (1 << 8)) s.fl1 ^= 1;
            if (op & (1 << 11)) s.fl2 = 0;
            if (op & (1 << 10)) s.fl2 ^= 1;
        }
        break;
    case 0x03:                                          // jump/call on flag in (FI = 0)
        if ((op & 2) ? false : true) {
            if (op & 1) pc_push();
            s.pc = bits(op, 4, 12) | bits(op, 2, 2) << 12;
        }
        break;
    case 0x04:
        if (op & 0x10) pc_pop_val();
        if (op & 0x08) loop_pop();
        if (op & 0x04) cntr_pop();
        if (op & 0x02) { if (op & 0x01) stat_pop(); else stat_push(); }
        break;
    case 0x05:
        if (s.astat & MVFLAG) {
            if (mr_field(s.core.mr, 2) & 0x80) { mr_set(s.core.mr, 2, 0xffff); mr_set(s.core.mr, 1, 0x8000); mr_set(s.core.mr, 0, 0); }
            else { mr_set(s.core.mr, 2, 0); mr_set(s.core.mr, 1, 0x7fff); mr_set(s.core.mr, 0, 0xffff); }
        }
        break;
    case 0x06: {                                        // DIVS
        uint32_t xop = alu_x((int)bits(op, 8, 3)), yop = alu_y((int)bits(op, 11, 2));
        temp = xop ^ yop;
        s.astat = (s.astat & ~QFLAG) | ((temp >> 10) & QFLAG);
        s.core.af = (uint16_t)((yop << 1) | (s.core.ay0 >> 15));
        s.core.ay0 = (uint16_t)((s.core.ay0 << 1) | (temp >> 15));
        break;
    }
    case 0x07: {                                        // DIVQ
        uint32_t xop = alu_x((int)bits(op, 8, 3));
        int32_t res = (s.astat & QFLAG) ? (int32_t)s.core.af + (int32_t)xop : (int32_t)s.core.af - (int32_t)xop;
        temp = (uint32_t)res ^ xop;
        s.astat = (s.astat & ~QFLAG) | ((temp >> 10) & QFLAG);
        s.core.af = (uint16_t)(((uint32_t)res << 1) | (s.core.ay0 >> 15));
        s.core.ay0 = (uint16_t)((s.core.ay0 << 1) | ((~temp >> 15) & 1));
        break;
    }
    case 0x08: break;
    case 0x09:
        temp = bits(op, 2, 3);
        dag_modify(temp, (temp & 4) | (op & 3));
        break;
    case 0x0a:
        if (cond(bits(op, 0, 4))) {
            s.pc = pc_pop_val();
            if (op & 0x10) stat_pop();
        }
        break;
    case 0x0b:
        if (cond(bits(op, 0, 4))) {
            if (op & 0x10) pc_push();
            s.pc = s.i[4 + bits(op, 6, 2)] & 0x3fff;
        }
        break;
    case 0x0c:
        if (op & (1 << 3)) s.mstat = (op & (1 << 2)) ? (s.mstat | MSTAT_GOMODE) : (s.mstat & ~MSTAT_GOMODE);
        if (op & (1 << 13)) s.mstat = (op & (1 << 12)) ? (s.mstat | MSTAT_INTEGER) : (s.mstat & ~MSTAT_INTEGER);
        if (op & (1 << 15)) s.mstat = (op & (1 << 14)) ? (s.mstat | MSTAT_TIMER) : (s.mstat & ~MSTAT_TIMER);
        if (op & (1 << 5)) s.mstat = (op & (1 << 4)) ? (s.mstat | MSTAT_BANK) : (s.mstat & ~MSTAT_BANK);
        if (op & (1 << 7)) s.mstat = (op & (1 << 6)) ? (s.mstat | MSTAT_REVERSE) : (s.mstat & ~MSTAT_REVERSE);
        if (op & (1 << 9)) s.mstat = (op & (1 << 8)) ? (s.mstat | MSTAT_STICKYV) : (s.mstat & ~MSTAT_STICKYV);
        if (op & (1 << 11)) s.mstat = (op & (1 << 10)) ? (s.mstat | MSTAT_SATURATE) : (s.mstat & ~MSTAT_SATURATE);
        update_mstat();
        break;
    case 0x0d: {                                        // movimiento entre registros
        const int dst = (int)bits(op, 4, 4), src = (int)bits(op, 0, 4);
        const uint32_t g = bits(op, 8, 4);
        int32_t v;
        switch (g & 3) { case 0: v = rreg0(src); break; case 1: v = rreg1(src); break; case 2: v = rreg2(src); break; default: v = rreg3(src); break; }
        switch (g >> 2) { case 0: wreg0(dst, v); break; case 1: wreg1(dst, v); break; case 2: wreg2(dst, v); break; default: wreg3(dst, v); break; }
        break;
    }
    case 0x0e: if (cond(bits(op, 0, 4))) shift_op(op, (int8_t)(int16_t)s.core.se); break;
    case 0x0f: if (bits(op, 11, 4) < 0xc) shift_op(op, (int8_t)op); break;
    case 0x10: {
        int32_t v = rreg0((int)bits(op, 0, 4));
        shift_op(op, (int8_t)(int16_t)s.core.se);
        wreg0((int)bits(op, 4, 4), v);
        break;
    }
    case 0x11:
        if (op & 0x8000) { pwrite_dag2(op, rreg0((int)bits(op, 4, 4))); shift_op(op, (int8_t)(int16_t)s.core.se); }
        else { shift_op(op, (int8_t)(int16_t)s.core.se); wreg0((int)bits(op, 4, 4), pread_dag2(op)); }
        break;
    case 0x12:
        if (op & 0x8000) { dwrite_dag1(op, (uint16_t)rreg0((int)bits(op, 4, 4))); shift_op(op, (int8_t)(int16_t)s.core.se); }
        else { shift_op(op, (int8_t)(int16_t)s.core.se); wreg0((int)bits(op, 4, 4), dread_dag1(op)); }
        break;
    case 0x13:
        if (op & 0x8000) { dwrite_dag2(op, (uint16_t)rreg0((int)bits(op, 4, 4))); shift_op(op, (int8_t)(int16_t)s.core.se); }
        else { shift_op(op, (int8_t)(int16_t)s.core.se); wreg0((int)bits(op, 4, 4), dread_dag2(op)); }
        break;
    case 0x14: case 0x15: case 0x16: case 0x17:        // DO UNTIL
        loop_push(op & 0x3ffff);
        pc_push();
        break;
    case 0x18: case 0x19: case 0x1a: case 0x1b: {     // JUMP
        uint32_t c = bits(op, 0, 4);
        if (cond(c)) {
            s.pc = bits(op, 4, 14);
            if (s.pc == s.ppc && c != 14) busy_loop_ = true;    // espera infinita hasta una IRQ
            else if (s.pc < s.ppc) loop_check(s.ppc);
        }
        break;
    }
    case 0x1c: case 0x1d: case 0x1e: case 0x1f:
        if (cond(bits(op, 0, 4))) { pc_push(); s.pc = bits(op, 4, 14); }
        break;
    case 0x20: case 0x21: if (cond(bits(op, 0, 4))) mac_op(op, false); break;
    case 0x22: case 0x23: if (cond(bits(op, 0, 4))) alu_op(op, false); break;
    case 0x24: case 0x25: if (cond(bits(op, 0, 4))) mac_op(op, true); break;
    case 0x26: case 0x27: if (cond(bits(op, 0, 4))) alu_op(op, true); break;
    case 0x28: case 0x29: { int32_t v = rreg0((int)bits(op, 0, 4)); mac_op(op, false); wreg0((int)bits(op, 4, 4), v); break; }
    case 0x2a: case 0x2b: { int32_t v = rreg0((int)bits(op, 0, 4)); alu_op(op, false); wreg0((int)bits(op, 4, 4), v); break; }
    case 0x2c: case 0x2d: { int32_t v = rreg0((int)bits(op, 0, 4)); mac_op(op, true); wreg0((int)bits(op, 4, 4), v); break; }
    case 0x2e: case 0x2f: { int32_t v = rreg0((int)bits(op, 0, 4)); alu_op(op, true); wreg0((int)bits(op, 4, 4), v); break; }
    case 0x30: case 0x31: case 0x32: case 0x33: wreg0((int)bits(op, 0, 4), sext(op >> 4, 14)); break;
    case 0x34: case 0x35: case 0x36: case 0x37: wreg1((int)bits(op, 0, 4), sext(op >> 4, 14)); break;
    case 0x38: case 0x39: case 0x3a: case 0x3b: wreg2((int)bits(op, 0, 4), sext(op >> 4, 14)); break;
    case 0x3c: case 0x3d: case 0x3e: case 0x3f: wreg3((int)bits(op, 0, 4), sext(op >> 4, 14)); break;
    default:
        if (hi < 0x50) { wreg0((int)bits(op, 0, 4), (int32_t)bits(op, 4, 16)); break; }
        if (hi < 0x60) {                                // con lectura/escritura de memoria de programa
            const bool mac = !(hi & 2), af = (hi & 4) != 0;
            if (hi < 0x58) {
                if (mac) mac_op(op, af); else alu_op(op, af);
                wreg0((int)bits(op, 4, 4), pread_dag2(op));
            } else {
                pwrite_dag2(op, rreg0((int)bits(op, 4, 4)));
                if (mac) mac_op(op, af); else alu_op(op, af);
            }
            break;
        }
        if (hi < 0x80) {                                // con lectura/escritura de memoria de datos
            const bool mac = !(hi & 2), af = (hi & 4) != 0, dag2 = (hi & 0x10) != 0, wr = (hi & 8) != 0;
            if (!wr) {
                if (mac) mac_op(op, af); else alu_op(op, af);
                wreg0((int)bits(op, 4, 4), dag2 ? dread_dag2(op) : dread_dag1(op));
            } else {
                uint16_t v = (uint16_t)rreg0((int)bits(op, 4, 4));
                if (dag2) dwrite_dag2(op, v); else dwrite_dag1(op, v);
                if (mac) mac_op(op, af); else alu_op(op, af);
            }
            break;
        }
        if (hi < 0xa0) {                                // DM(dirección inmediata)
            const uint32_t addr = bits(op, 4, 14);
            const int r = (int)bits(op, 0, 4);
            const uint32_t g = (hi >> 2) & 3;
            if (hi < 0x90) {
                uint16_t v = data_read(addr);
                switch (g) { case 0: wreg0(r, v); break; case 1: wreg1(r, v); break; case 2: wreg2(r, v); break; default: wreg3(r, v); break; }
            } else {
                int32_t v;
                switch (g) { case 0: v = rreg0(r); break; case 1: v = rreg1(r); break; case 2: v = rreg2(r); break; default: v = rreg3(r); break; }
                data_write(addr, (uint16_t)v);
            }
            break;
        }
        if (hi < 0xb0) { dwrite_dag1(op, (uint16_t)bits(op, 4, 16)); break; }
        if (hi < 0xc0) { dwrite_dag2(op, (uint16_t)bits(op, 4, 16)); break; }
        {                                               // 0xC0-0xFF: lectura doble DM + PM
            if (hi & 2) alu_op(op, false); else mac_op(op, false);
            uint16_t d = dread_dag1(op);
            switch ((hi >> 2) & 3) { case 0: s.core.ax0 = d; break; case 1: s.core.ax1 = d; break; case 2: s.core.mx0 = d; break; default: s.core.mx1 = d; break; }
            uint16_t p = pread_dag2(op >> 4);
            switch ((hi >> 4) & 3) { case 0: s.core.ay0 = p; break; case 1: s.core.ay1 = p; break; case 2: s.core.my0 = p; break; default: s.core.my1 = p; break; }
        }
        break;
    }
}
#include <algorithm>
#include <vector>
struct DcsProfDump { ~DcsProfDump() {
    if (!getenv("KI_DCSPROF")) return;
    std::vector<std::pair<uint64_t,int>> v; uint64_t tot=0;
    for (int i=0;i<0x4000;++i) if (g_dcs_prof[i]) { v.push_back({g_dcs_prof[i],i}); tot+=g_dcs_prof[i]; }
    std::sort(v.rbegin(), v.rend());
    fprintf(stderr,"[dcsprof] total %llu\n",(unsigned long long)tot);
    for (size_t k=0;k<v.size()&&k<40;++k) fprintf(stderr,"[dcsprof] %04x %llu\n",v[k].second,(unsigned long long)v[k].first);
    if (g_dcs_dbg) for (int a = 0; a < 0x180; ++a) fprintf(stderr, "[dcsprog] %04x: %06x\n", a, g_dcs_dbg->debug_prog(a));
} } g_dcs_prof_dump;
