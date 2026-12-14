// launcher.h — pantalla de inicio de ki1.exe: asistente de primera vez y pestañas de ajustes.
#pragma once
#include "settings.h"
#include "ui/launcher_core.h"
#include <SDL3/SDL.h>
#include <filesystem>
#include <memory>
#include <string>

struct LaunchRequest {
    enum Kind { Quit, Play } kind = Quit;
    // Pestaña Online: jugar solo, crear o unirse a una sala con código, o por IP (avanzado).
    enum Net { NetNone, NetRoomCreate, NetRoomJoin, NetHostIp, NetJoinIp } net = NetNone;
    std::string room_code;                   // NetRoomJoin
    std::string peer;                        // NetJoinIp: "ip[:puerto]"
    int delay = -99;                         // -99: el de game.ini; -1: automático; 0-8 cuadros
};

class Launcher {
public:
    Launcher(SDL_Window* win, SDL_Renderer* ren, std::filesystem::path data_dir);
    ~Launcher();
    // Bucle propio hasta que la persona pulse Jugar o cierre la ventana. Guarda los ajustes al salir.
    LaunchRequest run();
    void show_error(const std::string& msg);     // se ve como ventana emergente en la próxima run()
    std::filesystem::path ini_path() const { return config_path(data_); }
    // Pruebas: dibuja cada pantalla en <base>_<nombre>.png y vuelve.
    void screenshots(const std::string& base);

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
    std::filesystem::path data_;
};
