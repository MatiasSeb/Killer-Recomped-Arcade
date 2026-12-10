// zip_reader.cpp — sobre miniz (MIT).
#include "zip_reader.h"
#include "fsutil.h"
#include <miniz.h>

struct ZipReader::Impl {
    mz_zip_archive zip{};
    FILE* f = nullptr;
    bool open = false;
    ~Impl() {
        if (open) mz_zip_reader_end(&zip);
        if (f) fclose(f);
    }
};

ZipReader::ZipReader() : impl_(std::make_unique<Impl>()) {}
ZipReader::~ZipReader() = default;

bool ZipReader::open(const std::filesystem::path& path, std::string* err) {
    impl_ = std::make_unique<Impl>();
    entries_.clear();
    name_ = path_to_utf8(path.filename());
    impl_->f = fopen_u(path, "rb");
    if (!impl_->f) { if (err) *err = "no se pudo abrir " + name_; return false; }
    _fseeki64(impl_->f, 0, SEEK_END);
    uint64_t size = (uint64_t)_ftelli64(impl_->f);
    _fseeki64(impl_->f, 0, SEEK_SET);
    if (!mz_zip_reader_init_cfile(&impl_->zip, impl_->f, size, 0)) {
        if (err) *err = name_ + " no es un zip válido o está incompleto (" +
                        mz_zip_get_error_string(mz_zip_get_last_error(&impl_->zip)) + ")";
        return false;
    }
    impl_->open = true;
    mz_uint n = mz_zip_reader_get_num_files(&impl_->zip);
    for (mz_uint i = 0; i < n; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&impl_->zip, i, &st)) continue;
        entries_.push_back({st.m_filename, (uint64_t)st.m_uncomp_size, (uint32_t)st.m_crc32});
    }
    return true;
}

bool ZipReader::extract(size_t index, std::vector<uint8_t>& out, std::string* err) const {
    if (!impl_->open || index >= entries_.size()) { if (err) *err = "entrada inexistente"; return false; }
    out.resize((size_t)entries_[index].size);
    if (!mz_zip_reader_extract_to_mem(&impl_->zip, (mz_uint)index, out.data(), out.size(), 0)) {
        if (err) *err = name_ + " › " + entries_[index].name + ": dañado (" +
                        mz_zip_get_error_string(mz_zip_get_last_error(&impl_->zip)) + ")";
        return false;
    }
    return true;
}

static size_t write_cb(void* opaque, mz_uint64, const void* buf, size_t n) {
    return fwrite(buf, 1, n, (FILE*)opaque);
}

bool ZipReader::extract_to_file(size_t index, const std::filesystem::path& dst, std::string* err) const {
    if (!impl_->open || index >= entries_.size()) { if (err) *err = "entrada inexistente"; return false; }
    FILE* o = fopen_u(dst, "wb");
    if (!o) { if (err) *err = "no se pudo escribir " + path_to_utf8(dst); return false; }
    bool ok = mz_zip_reader_extract_to_callback(&impl_->zip, (mz_uint)index, write_cb, o, 0);
    ok = (fclose(o) == 0) && ok;
    if (!ok) {
        std::error_code ec; std::filesystem::remove(dst, ec);
        if (err) *err = name_ + " › " + entries_[index].name + ": no se pudo extraer (" +
                        mz_zip_get_error_string(mz_zip_get_last_error(&impl_->zip)) + ")";
    }
    return ok;
}

bool ZipReader::read_prefix(size_t index, size_t n, std::vector<uint8_t>& out, std::string* err) const {
    if (!impl_->open || index >= entries_.size()) { if (err) *err = "entrada inexistente"; return false; }
    mz_zip_reader_extract_iter_state* it = mz_zip_reader_extract_iter_new(&impl_->zip, (mz_uint)index, 0);
    if (!it) { if (err) *err = name_ + " › " + entries_[index].name + ": no se pudo leer"; return false; }
    out.resize(n);
    size_t got = mz_zip_reader_extract_iter_read(it, out.data(), n);
    mz_zip_reader_extract_iter_free(it);
    out.resize(got);
    return true;
}
