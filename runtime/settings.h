// settings.h — ajustes del jugador (video, audio, DIP del juego, controles) y su game.ini.
// Los comparten el menú F10 y el launcher.
#pragma once
#include "config.h"
#include "ui/strings.h"
#include <SDL3/SDL.h>
#include <cstdint>
#include <string>
#include <vector>

// ------------------------------------------------------------------ bits de entrada (MAME kinst)
enum KiButton {
    B_HQ, B_HM, B_HF, B_LQ, B_LM, B_LF, B_UP, B_DOWN, B_LEFT, B_RIGHT, B_START, B_COIN, B_COUNT
};
extern const char* const kButtonKeys[B_COUNT];        // claves de game.ini
extern const uint32_t kButtonBits[B_COUNT];
extern const char* const kDefaultKeysP1[B_COUNT];
extern const char* const kDefaultKeysP2[B_COUNT];
extern const char* const kDefaultPad[B_COUNT];

struct PadBinding { bool is_axis = false; int id = -1; };

// Con qué juega cada jugador ([input.pN] device = both | keyboard | pad).
enum class InputDevice { Both, Keyboard, Pad };

struct PlayerMap {
    SDL_Scancode keys[B_COUNT];
    PadBinding pad[B_COUNT];
    int pad_index = -1;
    InputDevice device = InputDevice::Both;
    bool uses_keyboard() const { return device != InputDevice::Pad; }
    bool uses_pad() const { return device != InputDevice::Keyboard; }
};

// Tablas de monedas de la placa (DIP 0x3E00, nombres de MAME). "Free Play" va aparte (free_play).
struct CoinageOption { uint32_t bits; const char* name; };
extern const CoinageOption kCoinage[];
extern const int kCoinageCount;

// DIP switches del juego (sección [game]).
struct GameDips {
    int blood_level = 3;                // 0 nada .. 3 alta
    bool blood_white = false, finishing = true, demo_sounds = true, warning = true, free_play = true;
    uint32_t coinage_bits = 0x3E00;
};

struct Settings {
    int volume = 100;                   // 0-400 %
    bool sound_filter = false;          // [audio] filter: paso bajo "como el mueble" (MAME no filtra)
    bool fullscreen = false, filter_linear = false, integer_scale = true, vsync = false, pace = true;
    int scanlines = 0;                  // 0 no, 1 suaves, 2 fuertes
    int crt = 0;                        // efecto CRT: 0 no, 1 suave, 2 marcado
    int scale = 3;                      // tamaño inicial de la ventana
    int display = 0;                    // monitor (0 = principal; posición en SDL_GetDisplays)
    int deadzone = 12000;
    bool check_updates = true;          // [launcher] avisar si hay versión nueva en GitHub
    std::string language = "auto";      // [launcher] language = auto | es | en
    int net_delay = -1;                 // [net] delay = auto (-1) | 0-8 cuadros
    std::string net_last_peer;          // [net] last_peer: la última IP a la que se unió (pestaña Online)
    GameDips game;
    PlayerMap players[2];

    void load(const Ini& ini);
    // Reescribe solo sus claves (Ini::update_file). Con `base` (los ajustes tal como se cargaron o se
    // guardaron la última vez) solo escribe lo que cambió respecto de ella: así no pisa lo que se
    // editó a mano en el archivo mientras el juego corría.
    bool save(const std::string& ini_path, const Settings* base = nullptr) const;
    // Claves cuyo valor difiere de lo que dice `cur` (o del valor por defecto si falta).
    std::vector<std::pair<std::string, std::string>> diff(const Ini& cur) const;
    uint32_t dsw() const;                             // DIP activos bajo, como los lee la placa
    void reset_bindings(int player);

    enum class Capture { Ignored, Done, Cancelled };
    // Asigna al botón `button` del jugador la tecla/botón del evento. Esc cancela; Supr lo deja libre;
    // una tecla/botón por acción dentro del mismo jugador; el mando usado pasa a ser el del jugador.
    // Botones del mando: se asignan al soltarlos; mantener uno kHoldCancelNs o más cancela.
    Capture capture(const SDL_Event& e, int player, int button, const std::vector<SDL_Gamepad*>& pads);

    SDL_DisplayID display_id() const;                 // el monitor elegido, o el principal si ya no está
    void apply_language() const;                      // set_language() según `language` y el sistema
    static constexpr uint64_t kHoldCancelNs = 1000000000ull;   // 1 s
    std::string key_label(int p, int b) const;        // "-" si no hay
    std::string pad_label(int p, int b) const;        // "-" si no hay; "+eje" para gatillos

private:
    int cap_button_ = -1;               // botón del mando pulsado durante la captura (esperando que se suelte)
    SDL_JoystickID cap_which_ = 0;
    uint64_t cap_t0_ = 0;
};
