// rooms.h — online con código de sala (hito 3): STUN, servidor de salas y perforación de NAT.
//
// room_connect() hace todo el camino hasta tener la dirección UDP del rival con el camino abierto
// en los dos sentidos; después sigue el saludo de siempre de netplay.cpp por el mismo socket
// (el NAT recuerda ese puerto). Bloquea: se corre en un hilo aparte mientras la ventana sigue viva.
// Protocolo del servidor en docs/salas.md.
#pragma once
#include "net/http.h"
#include "net/udp.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

enum class RoomError {
    None, NoServer, ServerDown, BadCode, NotFound, Full, Protocol, Version, Build, TooMany, BadReply, NoPunch, Cancelled,
};

// "k7q-m2x" / " K7Q M2X " -> "K7QM2X"; "" si no es un código posible (6 de 23456789ABCDEFGHJKMNPQRSTUVWXYZ).
std::string room_code_normalize(const std::string& s);
// "K7QM2X" -> "K7Q-M2X" (como se muestra y se dicta).
std::string room_code_pretty(const std::string& code);
// Retardo de entrada automático: la mitad del ping en cuadros (58,98 Hz), entre 2 y 8. Sin ping: 2.
int auto_delay_frames(int rtt_ms);
// Cuerpo de crear/unirse. public vacío: el servidor usa la IP de la petición.
std::string room_player_json(int proto, const std::string& version, uint64_t build, const std::string& pub, const std::string& local);
// Respuesta de error del servidor -> motivo (host_version: la versión del anfitrión si la manda).
RoomError room_error_from(int status, const std::string& body, std::string* host_version);
// Texto para la persona (español o inglés, como el resto de la interfaz).
std::string room_error_text(RoomError e, const std::string& host_version);

using HttpFn = std::function<bool(const std::string& method, const std::string& url, const std::string& body,
                                  const std::string& bearer, HttpResponse* out)>;
HttpFn default_http();          // http_request() con 5 s de espera

struct RoomRequest {
    std::string server;                 // "https://ki1-salas.x.workers.dev" (sin / al final)
    bool create = true;                 // false: unirse a `code`
    std::string code;
    int proto = 0;
    std::string version;
    uint64_t build = 0;
    std::vector<std::string> stun = {"stun.l.google.com:19302", "stun.cloudflare.com:3478"};
    int stun_ms = 1500;                 // espera máxima del STUN
    int poll_ms = 500;                  // anfitrión: cada cuánto pregunta si llegó el rival
    int punch_ms = 15000;               // perforación de NAT
};

// Lo que la ventana muestra mientras tanto (lo escribe el hilo de room_connect).
struct RoomProgress {
    enum Stage { Stun, Contacting, Waiting, Punching, Done };
    std::atomic<int> stage{Stun};
    std::mutex mu;
    std::string code;                   // "K7Q-M2X" en cuanto el servidor lo da (anfitrión)
    std::string get_code() { std::lock_guard<std::mutex> l(mu); return code; }
};

struct RoomResult {
    RoomError err = RoomError::None;
    std::string host_version;
    UdpAddr peer;                       // por dónde contestó el rival (su IP pública o la de casa)
    int rtt_ms = -1;                    // ping medido durante la perforación (-1: no se pudo medir)
};

RoomResult room_connect(UdpSocket& sock, const RoomRequest& req, const HttpFn& http, const std::atomic<bool>& cancel,
                        RoomProgress& progress);

// --- piezas sueltas (también para las pruebas)

// STUN por el socket del juego: la IP:puerto pública que ven los servidores. false si nadie contesta.
bool stun_query(UdpSocket& sock, const std::vector<std::string>& servers, int timeout_ms, const std::atomic<bool>& cancel,
                UdpAddr* pub);

struct PunchResult { bool ok = false; UdpAddr peer; int rtt_ms = -1; };
// Manda paquetes a todas las direcciones del rival a la vez hasta que el camino esté abierto en los
// dos sentidos. nonce: igual en los dos lados (sale del código de sala) para ignorar a terceros.
PunchResult nat_punch(UdpSocket& sock, const std::vector<UdpAddr>& candidates, uint64_t nonce, int timeout_ms,
                      const std::atomic<bool>& cancel);
uint64_t room_nonce(const std::string& code);
