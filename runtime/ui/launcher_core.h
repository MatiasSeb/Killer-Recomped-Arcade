// launcher_core.h — lo que el launcher decide y hace sin dibujar nada (se prueba en ki_tests).
#pragma once
#include "content/library.h"
#include "content/scan.h"
#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

enum class StartScreen { Wizard, Main };
// Main si la carpeta de datos tiene una biblioteca completa; si no, el asistente.
StartScreen decide_start(const std::filesystem::path& data_dir);
// Crea <datos>/config/game.ini desde la plantilla incluida si no existe; nunca toca uno existente.
bool ensure_config(const std::filesystem::path& data_dir, std::string* err);
inline std::filesystem::path config_path(const std::filesystem::path& data_dir) { return data_dir / "config" / "game.ini"; }

// Examina e instala en un hilo aparte, para que la ventana siga respondiendo.
class ImportJob {
public:
    ImportJob() = default;
    ImportJob(const ImportJob&) = delete;
    ImportJob& operator=(const ImportJob&) = delete;
    ~ImportJob() { wait(); }

    void scan(std::vector<std::filesystem::path> inputs);   // reemplaza el resultado anterior
    void install(std::filesystem::path data_dir);           // instala lo del último examen
    void wait();
    void cancel() { cancel_ = true; }        // detiene un examen (una instalación termina igual)
    bool running() const { return running_; }

    double progress() const { return progress_; }
    std::string step() const;
    // válidos cuando !running()
    const ScanResult& scan_result() const { return scan_; }
    bool ok() const { return ok_; }
    std::string error() const;
    const Library& library() const { return lib_; }

private:
    void launch(std::function<void()> fn);
    std::thread th_;
    std::atomic<bool> running_{false};
    std::atomic<double> progress_{0};
    std::atomic<bool> cancel_{false};
    mutable std::mutex mu_;
    std::string step_, err_;
    ScanResult scan_;
    Library lib_;
    bool ok_ = false;
};
