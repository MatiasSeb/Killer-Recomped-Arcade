// ide.h — controlador ATA/IDE en modo PIO, el mínimo que usa Killer Instinct.
// Registros (MAME kinst.cpp): CS0 en 0x10000100 + n*8 (n = 0..7), CS1 reg 6 en 0x10000170.
#pragma once
#include "disk.h"
#include <cstdint>

class Ide {
public:
    void attach(Disk* d) { disk_ = d; }
    void reset();
    uint32_t cs0_read(int reg);
    void     cs0_write(int reg, uint32_t v);
    uint32_t cs1_read(int reg);
    void     cs1_write(int reg, uint32_t v);
    void     tick(int cycles);              // completa comandos con demora
    bool     irq() const { return irq_ && !(devctl_ & 0x02); }

    // estado serializable (savestates)
    struct State {
        uint8_t  feature, error, nsect, sector, cyl_lo, cyl_hi, drvhead, status, devctl;
        uint8_t  irq, pending_cmd, writing;
        uint16_t log_heads, log_spt;
        uint32_t lba_cur, sectors_left, block_size, multiple;
        int32_t  delay;
        uint32_t buf_pos, buf_len;
        uint16_t buf[256 * 16];
    };
    void save(State& s) const;
    void load(const State& s);

private:
    uint32_t current_lba() const;
    void     set_lba(uint32_t lba);
    void     command(uint8_t cmd);
    void     finish_command();
    void     fill_read_block();
    void     commit_write_block();
    void     build_identify();

    Disk* disk_ = nullptr;
    uint8_t feature_ = 0, error_ = 0, nsect_ = 1, sector_ = 1, cyl_lo_ = 0, cyl_hi_ = 0, drvhead_ = 0xA0;
    uint8_t status_ = 0x50, devctl_ = 0;
    bool irq_ = false, writing_ = false;
    uint8_t pending_cmd_ = 0;
    uint16_t log_heads_ = 0, log_spt_ = 0;
    uint32_t sectors_left_ = 0, block_size_ = 1, multiple_ = 16;
    int32_t delay_ = -1;
    uint16_t buf_[256 * 16];
    uint32_t buf_pos_ = 0, buf_len_ = 0;   // en palabras de 16 bits
};
