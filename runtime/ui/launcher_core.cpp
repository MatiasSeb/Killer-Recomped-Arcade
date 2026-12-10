#include "ui/launcher_core.h"
#include "content/fsutil.h"
#include "ui/strings.h"
#include "embedded.h"
#include <cstdio>

namespace fs = std::filesystem;

StartScreen decide_start(const fs::path& data_dir) {
    Library lib; std::string err;
    return load_library(data_dir, &lib, &err) && lib.complete() ? StartScreen::Main : StartScreen::Wizard;
}

bool ensure_config(const fs::path& data_dir, std::string* err) {
    fs::path ini = config_path(data_dir);
    std::error_code ec;
    if (fs::exists(ini, ec)) return true;
    fs::create_directories(ini.parent_path(), ec);
    if (ec) { if (err) *err = fmt(S::ErrCreate, path_to_utf8(ini.parent_path())) + ": " + ec.message(); return false; }
    fs::path tmp = ini; tmp += ".tmp";
    FILE* f = fopen_u(tmp, "wb");
    if (!f) { if (err) *err = fmt(S::ErrWrite, path_to_utf8(ini)); return false; }
    bool ok = fwrite(kGameExampleIni, 1, kGameExampleIniSize, f) == kGameExampleIniSize;
    ok = fclose(f) == 0 && ok;
    if (ok) fs::rename(tmp, ini, ec);
    if (!ok || ec) { fs::remove(tmp, ec); if (err) *err = fmt(S::ErrWrite, path_to_utf8(ini)); return false; }
    return true;
}

void ImportJob::wait() { if (th_.joinable()) th_.join(); }

std::string ImportJob::step() const { std::lock_guard<std::mutex> l(mu_); return step_; }
std::string ImportJob::error() const { std::lock_guard<std::mutex> l(mu_); return err_; }

void ImportJob::launch(std::function<void()> fn) {
    wait();
    running_ = true;
    progress_ = 0;
    cancel_ = false;
    th_ = std::thread([this, fn]() { fn(); running_ = false; });
}

void ImportJob::scan(std::vector<fs::path> inputs) {
    launch([this, inputs]() {
        { std::lock_guard<std::mutex> l(mu_); step_.clear(); err_.clear(); }
        ScanResult r = ::scan(inputs, &cancel_);
        std::lock_guard<std::mutex> l(mu_);
        scan_ = std::move(r);
        progress_ = 1;
    });
}

void ImportJob::install(fs::path data_dir) {
    launch([this, data_dir]() {
        ScanResult sr;
        { std::lock_guard<std::mutex> l(mu_); sr = scan_; err_.clear(); ok_ = false; }
        Library lib; std::string err;
        bool ok = false;
        try {
            ok = ::install(sr, data_dir, &lib, &err, [this](const char* s, double p) {
                std::lock_guard<std::mutex> l(mu_);
                step_ = s ? s : "";
                progress_ = p;
            });
        } catch (const std::exception& e) {
            err = e.what();
        }
        std::lock_guard<std::mutex> l(mu_);
        if (!ok) {
            std::string where = path_to_utf8(data_dir);
            err_ = err.find(where) == std::string::npos ? where + ": " + err : err;
        }
        ok_ = ok;
        lib_ = lib;
        progress_ = 1;
    });
}
