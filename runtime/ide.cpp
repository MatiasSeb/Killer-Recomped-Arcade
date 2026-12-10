#include "ide.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

enum : uint8_t { ST_ERR = 0x01, ST_DRQ = 0x08, ST_DSC = 0x10, ST_DRDY = 0x40, ST_BSY = 0x80 };
// ciclos de CPU hasta completar un comando (KI_IDE_DELAY para experimentar)
static int ide_delay() { static int d = getenv("KI_IDE_DELAY") ? atoi(getenv("KI_IDE_DELAY")) : 2000; return d; }
#define kCmdDelay ide_delay()

void Ide::reset() {
    feature_ = 0; error_ = 1; nsect_ = 1; sector_ = 1; cyl_lo_ = cyl_hi_ = 0; drvhead_ = 0xA0;
    status_ = ST_DRDY | ST_DSC; devctl_ = 0; irq_ = false; writing_ = false; pending_cmd_ = 0;
    sectors_left_ = 0; block_size_ = 1; multiple_ = 16; delay_ = -1; buf_pos_ = buf_len_ = 0;
    if (disk_) { log_heads_ = (uint16_t)disk_->geometry().heads; log_spt_ = (uint16_t)disk_->geometry().spt; }
}

uint32_t Ide::current_lba() const {
    if (drvhead_ & 0x40)
        return ((uint32_t)(drvhead_ & 0x0F) << 24) | ((uint32_t)cyl_hi_ << 16) | ((uint32_t)cyl_lo_ << 8) | sector_;
    uint32_t cyl = ((uint32_t)cyl_hi_ << 8) | cyl_lo_, head = drvhead_ & 0x0F;
    uint32_t spt = log_spt_ ? log_spt_ : 1, heads = log_heads_ ? log_heads_ : 1;
    return (cyl * heads + head) * spt + (sector_ ? sector_ - 1 : 0);
}

void Ide::set_lba(uint32_t lba) {
    if (drvhead_ & 0x40) {
        sector_ = (uint8_t)lba; cyl_lo_ = (uint8_t)(lba >> 8); cyl_hi_ = (uint8_t)(lba >> 16);
        drvhead_ = (uint8_t)((drvhead_ & 0xF0) | ((lba >> 24) & 0x0F));
        return;
    }
    uint32_t spt = log_spt_ ? log_spt_ : 1, heads = log_heads_ ? log_heads_ : 1;
    uint32_t cyl = lba / (spt * heads), rem = lba % (spt * heads);
    drvhead_ = (uint8_t)((drvhead_ & 0xF0) | (rem / spt));
    sector_ = (uint8_t)(rem % spt + 1);
    cyl_lo_ = (uint8_t)cyl; cyl_hi_ = (uint8_t)(cyl >> 8);
}

static void put_string(uint16_t* id, int word, int nwords, const char* s) {
    // ATA: 2 caracteres por palabra, el primero en el byte alto
    size_t len = strlen(s);
    for (int i = 0; i < nwords; ++i) {
        char a = (size_t)(i * 2) < len ? s[i * 2] : ' ';
        char b = (size_t)(i * 2 + 1) < len ? s[i * 2 + 1] : ' ';
        id[word + i] = (uint16_t)(((uint8_t)a << 8) | (uint8_t)b);
    }
}

void Ide::build_identify() {
    memset(buf_, 0, 512);
    const DiskGeometry g = disk_ ? disk_->geometry() : DiskGeometry{};
    uint32_t total = disk_ ? disk_->sectors() : 0;
    buf_[0] = 0x045A;
    buf_[1] = (uint16_t)g.cyls; buf_[3] = (uint16_t)g.heads;
    buf_[4] = (uint16_t)(512 * g.spt); buf_[5] = 512; buf_[6] = (uint16_t)g.spt;
    // KI comprueba el modelo del disco: MAME pone "00" en 10-19 y "ST9150AG" en la palabra 27.
    for (int i = 10; i < 20; ++i) buf_[i] = ('0' << 8) | '0';
    put_string(buf_, 23, 4, "1.00");
    put_string(buf_, 27, 20, "ST9150AG");
    buf_[20] = 3; buf_[21] = 64; buf_[22] = 4;
    buf_[47] = 0x8000 | 16;           // READ/WRITE MULTIPLE hasta 16 sectores
    buf_[49] = 0x0200;                // LBA
    buf_[51] = 0x0200; buf_[53] = 1;
    buf_[54] = log_heads_ && log_spt_ ? (uint16_t)(total / (log_heads_ * log_spt_)) : (uint16_t)g.cyls;
    buf_[55] = log_heads_; buf_[56] = log_spt_;
    uint32_t cur = (uint32_t)buf_[54] * buf_[55] * buf_[56];
    buf_[57] = (uint16_t)cur; buf_[58] = (uint16_t)(cur >> 16);
    buf_[59] = (uint16_t)(0x100 | multiple_);
    buf_[60] = (uint16_t)total; buf_[61] = (uint16_t)(total >> 16);
    buf_pos_ = 0; buf_len_ = 256;
}

void Ide::fill_read_block() {
    uint32_t n = sectors_left_ < block_size_ ? sectors_left_ : block_size_;
    uint32_t lba = current_lba();
    for (uint32_t i = 0; i < n; ++i) {
        if (!disk_ || !disk_->read(lba + i, (uint8_t*)&buf_[i * 256])) {
            status_ = ST_DRDY | ST_DSC | ST_ERR; error_ = 0x10; irq_ = true; buf_len_ = 0; return;
        }
    }
    buf_pos_ = 0; buf_len_ = n * 256;
    status_ = ST_DRDY | ST_DSC | ST_DRQ;
    irq_ = true;
}

void Ide::commit_write_block() {
    uint32_t n = buf_len_ / 256, lba = current_lba();
    for (uint32_t i = 0; i < n; ++i) if (disk_) disk_->write(lba + i, (const uint8_t*)&buf_[i * 256]);
    sectors_left_ -= n;
    nsect_ = (uint8_t)(nsect_ - n);
    set_lba(lba + n);
}

void Ide::command(uint8_t cmd) {
    irq_ = false;
    error_ = 0;
    pending_cmd_ = cmd;
    switch (cmd) {
    case 0x20: case 0x21: case 0xC4: case 0x40: case 0x41:      // READ SECTORS / READ MULTIPLE / VERIFY
        sectors_left_ = nsect_ ? nsect_ : 256;
        block_size_ = (cmd == 0xC4) ? multiple_ : 1;
        status_ = ST_BSY; delay_ = kCmdDelay; writing_ = false;
        return;
    case 0x30: case 0x31: case 0xC5:                             // WRITE SECTORS / WRITE MULTIPLE
        sectors_left_ = nsect_ ? nsect_ : 256;
        block_size_ = (cmd == 0xC5) ? multiple_ : 1;
        writing_ = true; buf_pos_ = 0;
        buf_len_ = 256 * (sectors_left_ < block_size_ ? sectors_left_ : block_size_);
        status_ = ST_DRDY | ST_DSC | ST_DRQ;                     // el host escribe el primer bloque ya
        return;
    case 0xEC:                                                   // IDENTIFY DEVICE
        status_ = ST_BSY; delay_ = kCmdDelay;
        return;
    case 0xC6:                                                   // SET MULTIPLE MODE
        if (nsect_ == 0 || nsect_ > 16 || (nsect_ & (nsect_ - 1))) { error_ = 0x04; }
        else multiple_ = nsect_;
        status_ = ST_BSY; delay_ = kCmdDelay;
        return;
    case 0x91:                                                   // INITIALIZE DEVICE PARAMETERS
        log_spt_ = nsect_; log_heads_ = (uint16_t)((drvhead_ & 0x0F) + 1);
        status_ = ST_BSY; delay_ = kCmdDelay;
        return;
    default:                                                     // RECALIBRATE, SEEK, IDLE, SET FEATURES...
        if ((cmd & 0xF0) == 0x10 || (cmd & 0xF0) == 0x70 || cmd == 0xEF || (cmd >= 0xE0 && cmd <= 0xE5) ||
            cmd == 0x90 || cmd == 0x94 || cmd == 0x95 || cmd == 0x96 || cmd == 0x97 || cmd == 0x98 || cmd == 0x99) {
            if (cmd == 0x90) error_ = 0x01;                      // diagnóstico OK
            status_ = ST_BSY; delay_ = kCmdDelay;
            return;
        }
        fprintf(stderr, "[ide] comando no soportado 0x%02x\n", cmd);
        error_ = 0x04; status_ = ST_DRDY | ST_DSC | ST_ERR; irq_ = true;
        return;
    }
}

void Ide::finish_command() {
    switch (pending_cmd_) {
    case 0x20: case 0x21: case 0xC4:
        fill_read_block();
        return;
    case 0x40: case 0x41:
        set_lba(current_lba() + sectors_left_); nsect_ = 0; sectors_left_ = 0;
        status_ = ST_DRDY | ST_DSC; irq_ = true;
        return;
    case 0x30: case 0x31: case 0xC5:
        if (sectors_left_ > 0) {
            buf_pos_ = 0;
            buf_len_ = 256 * (sectors_left_ < block_size_ ? sectors_left_ : block_size_);
            status_ = ST_DRDY | ST_DSC | ST_DRQ;
        } else {
            status_ = ST_DRDY | ST_DSC;
            writing_ = false;
            if (disk_) disk_->flush_overlay();
        }
        irq_ = true;
        return;
    case 0xEC:
        build_identify();
        status_ = ST_DRDY | ST_DSC | ST_DRQ; irq_ = true;
        return;
    default:
        status_ = ST_DRDY | ST_DSC | (error_ & 0x04 ? ST_ERR : 0); irq_ = true;
        return;
    }
}

void Ide::tick(int cycles) {
    if (delay_ < 0) return;
    delay_ -= cycles;
    if (delay_ < 0) { delay_ = -1; finish_command(); }
}

uint32_t Ide::cs0_read(int reg) {
    switch (reg) {
    case 0: {
        if (!(status_ & ST_DRQ) || writing_) return 0;
        uint16_t v = buf_[buf_pos_++];
        if (buf_pos_ >= buf_len_) {
            status_ &= ~ST_DRQ;
            if (pending_cmd_ == 0x20 || pending_cmd_ == 0x21 || pending_cmd_ == 0xC4) {
                uint32_t n = buf_len_ / 256;
                sectors_left_ -= n;
                nsect_ = (uint8_t)(nsect_ - n);
                set_lba(current_lba() + n);
                if (sectors_left_ > 0) { status_ = ST_BSY; delay_ = kCmdDelay / 4; }
                else status_ = ST_DRDY | ST_DSC;
            } else status_ = ST_DRDY | ST_DSC;
        }
        return v;
    }
    case 1: return error_;
    case 2: return nsect_;
    case 3: return sector_;
    case 4: return cyl_lo_;
    case 5: return cyl_hi_;
    case 6: return drvhead_;
    case 7: irq_ = false; return (drvhead_ & 0x10) ? 0 : status_;   // solo hay disco maestro
    default: return 0xFF;
    }
}

void Ide::cs0_write(int reg, uint32_t v) {
    uint8_t b = (uint8_t)v;
    switch (reg) {
    case 0:
        if (writing_ && (status_ & ST_DRQ)) {
            buf_[buf_pos_++] = (uint16_t)v;
            if (buf_pos_ >= buf_len_) {
                commit_write_block();
                status_ = ST_BSY; delay_ = kCmdDelay;
            }
        }
        return;
    case 1: feature_ = b; return;
    case 2: nsect_ = b; return;
    case 3: sector_ = b; return;
    case 4: cyl_lo_ = b; return;
    case 5: cyl_hi_ = b; return;
    case 6: drvhead_ = b; return;
    case 7: if (!(drvhead_ & 0x10)) command(b); return;
    default: return;
    }
}

uint32_t Ide::cs1_read(int reg) {
    if (reg == 6) return (drvhead_ & 0x10) ? 0 : status_;   // alt status (no limpia IRQ)
    return 0xFF;
}

void Ide::cs1_write(int reg, uint32_t v) {
    if (reg != 6) return;
    uint8_t old = devctl_;
    devctl_ = (uint8_t)v;
    if ((devctl_ & 0x04) && !(old & 0x04)) {          // SRST
        status_ = ST_BSY;
    } else if (!(devctl_ & 0x04) && (old & 0x04)) {
        uint8_t keep = devctl_;
        reset();
        devctl_ = keep;
    }
}

void Ide::save(State& s) const {
    s.feature = feature_; s.error = error_; s.nsect = nsect_; s.sector = sector_; s.cyl_lo = cyl_lo_; s.cyl_hi = cyl_hi_;
    s.drvhead = drvhead_; s.status = status_; s.devctl = devctl_; s.irq = irq_; s.pending_cmd = pending_cmd_;
    s.writing = writing_; s.log_heads = log_heads_; s.log_spt = log_spt_; s.lba_cur = 0;
    s.sectors_left = sectors_left_; s.block_size = block_size_; s.multiple = multiple_; s.delay = delay_;
    s.buf_pos = buf_pos_; s.buf_len = buf_len_; memcpy(s.buf, buf_, sizeof buf_);
}

void Ide::load(const State& s) {
    feature_ = s.feature; error_ = s.error; nsect_ = s.nsect; sector_ = s.sector; cyl_lo_ = s.cyl_lo; cyl_hi_ = s.cyl_hi;
    drvhead_ = s.drvhead; status_ = s.status; devctl_ = s.devctl; irq_ = s.irq; pending_cmd_ = s.pending_cmd;
    writing_ = s.writing; log_heads_ = s.log_heads; log_spt_ = s.log_spt;
    sectors_left_ = s.sectors_left; block_size_ = s.block_size; multiple_ = s.multiple; delay_ = s.delay;
    buf_pos_ = s.buf_pos; buf_len_ = s.buf_len; memcpy(buf_, s.buf, sizeof buf_);
}
