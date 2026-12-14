// netplay.h — 1vs1 online con rollback (estilo GGPO) sobre UDP, y modo de prueba local.
//
// Modelo:
//   * Lo único que viaja por la red son las entradas de cada jugador por frame (un uint32 del
//     puerto P1/P2, activo bajo). El anfitrión es el jugador 1 y el invitado el jugador 2.
//   * Retardo de entrada D: lo que pulsas en el frame F se aplica en F + D.
//   * Si la entrada remota de un frame aún no llegó, se predice repitiendo la última conocida. Al
//     llegar la real y no coincidir, se restaura la instantánea de ese frame y se re-simula hasta
//     el presente sin mostrar imagen ni sonido (máximo max_rollback frames; si no, se espera).
//   * En modo red, cada frame se reanuda por el mismo camino (KiRedirect tras el VBLANK), haya o no
//     rollback: así un frame re-simulado se ejecuta exactamente igual que uno normal.
//   * Cada 60 frames confirmados se intercambia un hash de la RAM para detectar desincronización.
#pragma once
#include "machine.h"
#include "net/http.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Versión del protocolo online (dos exe con distinta versión no se conectan).
int net_protocol_version();

// Huella de la partida online: contenido (ROM + disco + código recompilado) más la versión y el
// commit del exe. Dos versiones distintas pueden simular distinto, así que no se conectan.
inline uint64_t net_build_id(uint64_t content, const char* version, const char* commit) {
    uint64_t h = content ^ 0xcbf29ce484222325ull;
    for (const char* s : {version, "|", commit})
        for (; *s; ++s) { h ^= (uint8_t)*s; h *= 0x100000001b3ull; }
    return h;
}

struct NetHooks {
    std::function<uint32_t(int which, uint64_t frame)> local_input; // puerto (activo bajo) del jugador local para ese frame; which=1 sólo en prueba local
    std::function<bool()> pump_events;                // procesa eventos de ventana; false = salir
    std::function<void(const uint16_t*)> present;     // mostrar un frame confirmado
    std::function<void(double extra_frames)> pace;    // esperar al próximo frame (+extra para frenar)
    std::function<void(bool play)> audio;             // sacar el audio del frame (play=false: descartar)
    std::function<void(const char*)> status;          // texto para el título de la ventana
    // Sala con código (opcional): procesa eventos y dibuja la espera con la etapa (RoomProgress::Stage)
    // y el código; false = cancelar. Sin esto se usa pump_events.
    std::function<bool(int stage, const std::string& code)> room_wait;
};

struct NetConfig {
    bool local_test = false;     // sin red: el "remoto" es el jugador 2 local (--rollback-test)
    int forced_rollback = 0;     // prueba local: retroceder N frames cada 7 aunque no haga falta
    bool host = true;
    std::string peer_addr;       // invitado: IP del anfitrión
    int port = 7845;
    int delay = 2;               // frames de retardo de entrada (-1: automático según el ping, lo decide el anfitrión)
    int max_rollback = 8;
    int lag_ms = 0;              // pruebas: latencia artificial de salida
    int loss_pct = 0;            // pruebas: % de paquetes perdidos a propósito
    int timeout_s = 120;         // espera de conexión
    // Sala con código (hito 3): host=true crea la sala, false se une a room_code.
    bool room = false;
    std::string room_server;     // "https://ki1-salas.<cuenta>.workers.dev"
    std::string room_code;
    std::string version;         // versión del exe, para que el servidor diga quién no coincide
    std::function<bool(const std::string&, const std::string&, const std::string&, const std::string&, HttpResponse*)>
        room_http;               // pruebas: reemplaza las peticiones HTTP
};

class NetLink;

class NetSession {
public:
    NetSession();
    ~NetSession();
    // Conecta (anfitrión: espera al invitado; invitado: saluda) y acuerda DIPs y retardo.
    // `dsw` entra con los DIPs locales y sale con los del anfitrión.
    // opdata: el anfitrión pasa su zona de operador; el invitado la recibe ahí.
    bool start(const NetConfig& cfg, uint64_t build_hash, uint32_t* dsw, std::vector<uint8_t>* opdata, NetHooks hooks, std::string* err);
    FrameAction on_vblank(Machine& m, const uint16_t* fb, InputFrame& in);
    void stop();

    uint64_t rollbacks() const { return rollbacks_; }
    uint64_t resim_frames() const { return resim_frames_; }
    bool desynced() const { return desync_frame_ != ~0ull; }

private:
    static constexpr int RING = 512;          // historial de entradas (frames)
    static constexpr int SNAPS = 16;          // instantáneas guardadas

    struct Slot { uint64_t frame = ~0ull; uint32_t local = 0xFFFFFFFF, remote = 0xFFFFFFFF, used = 0xFFFFFFFF; bool remote_known = false; };
    Slot& slot(uint64_t f) { return ring_[f % RING]; }
    uint32_t local_at(uint64_t f);
    uint32_t remote_for(uint64_t f);           // conocida o predicha
    void fill_input(uint64_t f, InputFrame& in);
    void receive();
    void send_inputs(uint64_t live);
    void store_remote(uint64_t f, uint32_t v);
    void check_hashes(uint64_t live);
    bool connect_room(uint64_t build_hash, std::string* err);

    NetConfig cfg_;
    NetHooks hooks_;
    NetLink* link_ = nullptr;
    std::vector<Slot> ring_;
    std::vector<Machine::Snapshot> snaps_;
    uint64_t live_ = 0;                        // próximo frame "real" (no re-simulado)
    uint64_t sampled_upto_ = 0;                // entradas locales tomadas hasta este frame (+D)
    bool any_sampled_ = false;
    uint64_t remote_confirmed_ = 0;            // todas las entradas remotas < este frame se conocen
    uint64_t remote_latest_ = 0;               // frame más nuevo recibido (+1)
    uint64_t remote_ack_ = 0;                  // el otro ya tiene nuestras entradas < este frame
    uint64_t verified_ = 0;                    // frames < verified_ usaron la entrada remota real
    uint64_t last_rx_ms_ = 0;
    uint64_t rollbacks_ = 0, resim_frames_ = 0;
    // hashes para detectar desincronización
    struct HashRec { uint64_t frame = ~0ull, hash = 0; };
    HashRec my_hashes_[8];
    HashRec peer_hash_;
    HashRec last_sent_hash_;
    uint64_t desync_frame_ = ~0ull;
    uint64_t hashed_upto_ = 0;
    uint64_t last_ok_hash_ = 0;
    bool started_ = false, just_resimmed_ = false, peer_left_ = false;
    uint64_t start_frame_ = 0, last_forced_ = ~0ull;
};
