// chd_reader.cpp — sobre libchdr (BSD-3).
#include "chd_reader.h"
#include "fsutil.h"
#include "hash.h"
#include <libchdr/chd.h>
#include <algorithm>
#include <cstring>

static std::string fname(const std::filesystem::path& p) { return path_to_utf8(p.filename()); }

bool chd_probe(const std::filesystem::path& path, ChdInfo* out, std::string* err) {
    FILE* f = fopen_u(path, "rb");
    if (!f) { if (err) *err = "no se pudo abrir " + fname(path); return false; }
    chd_header h{};
    chd_error e = chd_read_header_file(f, &h);
    fclose(f);
    if (e != CHDERR_NONE) { if (err) *err = fname(path) + " no es un CHD válido (" + chd_error_string(e) + ")"; return false; }
    out->version = h.version;
    out->logical_bytes = h.logicalbytes;
    out->hunk_bytes = h.hunkbytes;
    out->raw_sha1 = to_hex(std::span<const uint8_t>(h.rawsha1, 20));
    return true;
}

struct MemFile { const uint8_t* d; size_t n; uint64_t size; int64_t pos; };
static uint64_t mem_fsize(void* f) { return ((MemFile*)f)->size; }
static size_t mem_fread(void* buf, size_t sz, size_t cnt, void* f) {
    MemFile* m = (MemFile*)f;
    if (m->pos < 0 || (uint64_t)m->pos >= m->n) return 0;
    size_t want = sz * cnt, have = m->n - (size_t)m->pos;
    size_t take = want < have ? want : have;
    memcpy(buf, m->d + m->pos, take);
    m->pos += (int64_t)take;
    return sz ? take / sz : 0;
}
static int mem_fclose(void*) { return 0; }
static int mem_fseek(void* f, int64_t off, int whence) {
    MemFile* m = (MemFile*)f;
    if (whence == SEEK_SET) m->pos = off; else if (whence == SEEK_CUR) m->pos += off; else m->pos = (int64_t)m->size + off;
    return 0;
}

bool chd_probe_memory(const uint8_t* head, size_t n, uint64_t file_size, ChdInfo* out, std::string* err) {
    static const core_file_callbacks cb = {mem_fsize, mem_fread, mem_fclose, mem_fseek};
    MemFile m{head, n, file_size, 0};
    chd_header h{};
    chd_error e = chd_read_header_core_file_callbacks(&cb, &m, &h);
    if (e != CHDERR_NONE) { if (err) *err = std::string("no es un CHD válido (") + chd_error_string(e) + ")"; return false; }
    out->version = h.version;
    out->logical_bytes = h.logicalbytes;
    out->hunk_bytes = h.hunkbytes;
    out->raw_sha1 = to_hex(std::span<const uint8_t>(h.rawsha1, 20));
    return true;
}

bool chd_extract(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string* err,
                 std::function<void(double)> progress) {
    FILE* f = fopen_u(path, "rb");
    if (!f) { if (err) *err = "no se pudo abrir " + fname(path); return false; }
    chd_file* chd = nullptr;
    chd_error e = chd_open_file(f, CHD_OPEN_READ, nullptr, &chd);
    if (e != CHDERR_NONE) {
        fclose(f);
        if (err) *err = fname(path) + " no se pudo abrir como CHD (" + chd_error_string(e) + ")";
        return false;
    }
    const chd_header* h = chd_get_header(chd);
    // Un CHD v3/v4 dañado o fabricado puede declarar más bloques de los que caben en logicalbytes:
    // sin esto, el último memcpy escribiría fuera de `out`.
    if (h->hunkbytes == 0 || h->totalhunks == 0 || (uint64_t)h->totalhunks * h->hunkbytes < h->logicalbytes ||
        (uint64_t)(h->totalhunks - 1) * h->hunkbytes >= h->logicalbytes) {
        chd_close(chd);
        fclose(f);
        if (err) *err = fname(path) + " está dañado (CHD inconsistente: bloques y tamaño no cuadran)";
        return false;
    }
    std::string want = to_hex(std::span<const uint8_t>(h->rawsha1, 20));
    out.assign((size_t)h->logicalbytes, 0);
    std::vector<uint8_t> hunk(h->hunkbytes);
    Sha1 sha;
    bool ok = true;
    for (uint32_t i = 0; i < h->totalhunks && ok; ++i) {
        e = chd_read(chd, i, hunk.data());
        if (e != CHDERR_NONE) {
            if (err) *err = fname(path) + " está dañado (bloque " + std::to_string(i) + ": " + chd_error_string(e) + ")";
            ok = false;
            break;
        }
        uint64_t off = (uint64_t)i * h->hunkbytes;
        size_t n = (size_t)std::min<uint64_t>(h->hunkbytes, h->logicalbytes - off);
        memcpy(out.data() + off, hunk.data(), n);
        sha.update(hunk.data(), n);
        if (progress && (i % 256 == 0)) progress((double)i / h->totalhunks);
    }
    chd_close(chd);
    fclose(f);
    if (ok && to_hex(sha.final()) != want) {
        if (err) *err = fname(path) + " está dañado (SHA1 no coincide)";
        ok = false;
    }
    if (!ok) { out.clear(); return false; }
    if (progress) progress(1.0);
    return true;
}
