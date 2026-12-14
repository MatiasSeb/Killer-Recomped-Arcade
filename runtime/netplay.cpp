// netplay.cpp — ver netplay.h.
#include "netplay.h"
#include "net/rooms.h"
#include "net/udp.h"
#include "ui/strings.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>

#include <atomic>
#include <thread>

namespace {
constexpr uint32_t kMagic = 0x4E31494Bu;      // "KI1N"
constexpr uint8_t kVersion = 3;          // 2: huella sin zona de operador + PK_OPDATA; 3: salas con código
enum : uint8_t { PK_HELLO = 1, PK_HELLO_ACK = 2, PK_INPUT = 3, PK_BYE = 4, PK_REJECT = 5, PK_OPDATA = 6, PK_OPACK = 7 };
constexpr size_t kOpChunk = 256;          // bytes de zona de operador por paquete (caben en inputs[])
constexpr uint64_t kOpTimeoutMs = 10000;
constexpr uint32_t kNeutral = 0xFFFFFFFFu;

#pragma pack(push, 1)
struct Packet {
    uint32_t magic;
    uint8_t type, version, count, flags;
    uint64_t build;          // HELLO: huella del build (código recompilado incluido)
    uint32_t dsw, delay;     // HELLO_ACK: DIPs y retardo que impone el anfitrión
    uint32_t frame0;         // INPUT: frame de inputs[0]
    uint32_t ack;            // ya tengo todas tus entradas < ack
    uint64_t hash_frame, hash;
    uint32_t inputs[64];
};
#pragma pack(pop)
constexpr int kHeader = (int)offsetof(Packet, inputs);

uint64_t now_ms() { return SDL_GetTicks(); }

uint64_t hash_snapshot(const Machine::Snapshot& s) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        size_t i = 0;
        for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, b + i, 8); h = (h ^ w) * 1099511628211ull; }
        for (; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    mix(s.ram1.data(), s.ram1.size());
    mix(s.ram2.data(), s.ram2.size());
    mix(s.cpu.r, sizeof s.cpu.r);
    mix(&s.cpu.pc, sizeof s.cpu.pc);
    mix(s.dcs.data(), s.dcs.size());
    return h;
}
}  // namespace

int net_protocol_version() { return kVersion; }

// ================================================================== transporte UDP
class NetLink {
public:
    bool open(int port, std::string* err) {
        std::string why;
        if (sock_.open((uint16_t)port, &why)) return true;
        *err = why == "socket" || why == "WSAStartup" ? std::string(tr(S::NetSocket)) : fmt(S::NetPort, port);
        return false;
    }
    UdpSocket& socket() { return sock_; }
    bool set_peer(const std::string& host, int port, std::string* err) {
        if (!udp_resolve(host, (uint16_t)port, &peer_)) { *err = fmt(S::NetResolve, host); return false; }
        return true;
    }
    void set_peer(const UdpAddr& a) { peer_ = a; }
    void send(const Packet& p, int len) {
        if (!peer_.valid()) return;
        if (loss_pct_ > 0) {                            // pérdida artificial (pruebas)
            rng_ = rng_ * 1664525u + 1013904223u;
            if ((int)((rng_ >> 8) % 100) < loss_pct_) return;
        }
        if (lag_ms_ > 0) {
            Delayed d;
            d.due = now_ms() + (uint64_t)lag_ms_;
            d.data.assign((const uint8_t*)&p, (const uint8_t*)&p + len);
            delayed_.push_back(std::move(d));
            flush();
            return;
        }
        sock_.send_to(peer_, &p, len);
    }
    void flush() {
        uint64_t t = now_ms();
        while (!delayed_.empty() && delayed_.front().due <= t) {
            auto& d = delayed_.front();
            sock_.send_to(peer_, d.data.data(), (int)d.data.size());
            delayed_.pop_front();
        }
    }
    // Lee un paquete si hay. El anfitrión por IP adopta como rival al primero que le escribe; con
    // sala el rival ya viene dado y se ignora a cualquier otro (y los restos de STUN o perforación,
    // que son más cortos que la cabecera o tienen otro "magic").
    int recv(Packet& p) {
        flush();
        UdpAddr from;
        int n = sock_.recv_from(&p, (int)sizeof p, &from);
        if (n < kHeader) return -1;
        if (!peer_.valid()) peer_ = from;
        else if (from != peer_) return -1;
        return n;
    }
    std::string peer_str() const { return peer_.str(); }
    int lag_ms_ = 0, loss_pct_ = 0;

private:
    struct Delayed { uint64_t due; std::vector<uint8_t> data; };
    UdpSocket sock_;
    UdpAddr peer_;
    std::deque<Delayed> delayed_;
    uint32_t rng_ = 12345;
};

// ================================================================== sesión
NetSession::NetSession() : ring_(RING), snaps_(SNAPS) {}
NetSession::~NetSession() { stop(); }

void NetSession::stop() {
    if (link_) {
        Packet p{};
        p.magic = kMagic; p.type = PK_BYE; p.version = kVersion;
        link_->lag_ms_ = 0;                        // el adiós sale ya, sin la latencia artificial
        link_->loss_pct_ = 0;
        for (int i = 0; i < 3; ++i) link_->send(p, kHeader);
        delete link_;
        link_ = nullptr;
    }
}

// FNV-1a de 64 bits (comprobar que la zona de operador llegó entera).
static uint64_t fnv64(const std::vector<uint8_t>& d) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : d) h = (h ^ b) * 1099511628211ull;
    return h;
}

bool NetSession::start(const NetConfig& cfg, uint64_t build_hash, uint32_t* dsw, std::vector<uint8_t>* opdata,
                       NetHooks hooks, std::string* err) {
    cfg_ = cfg;
    hooks_ = std::move(hooks);
    if (cfg_.local_test) return true;

    link_ = new NetLink();
    // Con sala, puerto al azar: el servidor y la perforación se encargan de que el rival lo sepa.
    if (!link_->open(cfg_.room ? 0 : (cfg_.host ? cfg_.port : 0), err)) return false;
    char msg[160];
    if (cfg_.room) {
        if (!connect_room(build_hash, err)) return false;
        snprintf(msg, sizeof msg, "Sala lista: saludando a %s...", link_->peer_str().c_str());
    } else {
        if (cfg_.delay < 0) cfg_.delay = 2;     // automático sin sala: no hay ping todavía
        if (!cfg_.host && !link_->set_peer(cfg_.peer_addr, cfg_.port, err)) return false;
        if (cfg_.host) snprintf(msg, sizeof msg, "Esperando al rival en el puerto UDP %d...", cfg_.port);
        else snprintf(msg, sizeof msg, "Conectando con %s:%d...", cfg_.peer_addr.c_str(), cfg_.port);
    }
    link_->lag_ms_ = cfg_.lag_ms;
    link_->loss_pct_ = cfg_.loss_pct;
    hooks_.status(msg);
    fprintf(stderr, "[net] %s\n", msg);

    // Tras el saludo, el anfitrión manda su zona de operador (auditorías/ajustes del disco) en trozos
    // de kOpChunk bytes hasta que el invitado confirme; así los dos arrancan con el mismo disco.
    const uint64_t t0 = now_ms();
    uint64_t last_hello = 0, last_chunks = 0, t_ack = 0;
    bool hello_done = false;
    std::vector<bool> have;
    uint64_t want_hash = 0;
    for (;;) {
        if (!hooks_.pump_events()) { *err = tr(S::NetCancelled); return false; }
        uint64_t t = now_ms();
        if (!hello_done && t - t0 > (uint64_t)cfg_.timeout_s * 1000) { *err = tr(S::NetTimeout); return false; }
        if (hello_done && t - t_ack > kOpTimeoutMs) {
            *err = tr(cfg_.host ? S::NetGuestNoAck : S::NetNoHostData);
            return false;
        }
        if (!cfg_.host && !hello_done && t - last_hello > 200) {
            Packet p{};
            p.magic = kMagic; p.type = PK_HELLO; p.version = kVersion; p.build = build_hash;
            link_->send(p, kHeader);
            last_hello = t;
        }
        if (cfg_.host && hello_done && t - last_chunks > 100) {
            for (size_t off = 0; off < opdata->size(); off += kOpChunk) {
                Packet c{};
                c.magic = kMagic; c.type = PK_OPDATA; c.version = kVersion;
                c.frame0 = (uint32_t)off;
                c.ack = (uint32_t)opdata->size();
                size_t n = std::min<size_t>(kOpChunk, opdata->size() - off);
                memcpy(c.inputs, opdata->data() + off, n);
                link_->send(c, kHeader + (int)n);
            }
            last_chunks = t;
        }
        Packet p;
        int n;
        bool done = false;
        while ((n = link_->recv(p)) > 0) {
            if (p.magic != kMagic || p.version != kVersion) continue;
            if (cfg_.host && p.type == PK_HELLO) {
                Packet r{};
                r.magic = kMagic; r.version = kVersion;
                if (p.build != build_hash) {
                    r.type = PK_REJECT;
                    link_->send(r, kHeader);
                    *err = tr(S::NetVersionMismatch);
                    return false;
                }
                r.type = PK_HELLO_ACK; r.build = build_hash; r.dsw = *dsw; r.delay = (uint32_t)cfg_.delay;
                r.hash_frame = opdata->size(); r.hash = fnv64(*opdata);
                link_->send(r, kHeader);
                if (!hello_done) { hello_done = true; t_ack = t; }
            } else if (cfg_.host && hello_done && (p.type == PK_OPACK || p.type == PK_INPUT)) {
                done = true;               // un INPUT también confirma: el invitado ya está jugando
            } else if (!cfg_.host && p.type == PK_HELLO_ACK && !hello_done) {
                *dsw = p.dsw;
                cfg_.delay = (int)p.delay;
                if (p.hash_frame == 0 || p.hash_frame > 1u << 20) { *err = tr(S::NetBadSize); return false; }
                opdata->assign((size_t)p.hash_frame, 0);
                have.assign((opdata->size() + kOpChunk - 1) / kOpChunk, false);
                want_hash = p.hash;
                hello_done = true;
                t_ack = t;
            } else if (!cfg_.host && p.type == PK_OPDATA && hello_done) {
                size_t off = p.frame0, len = (size_t)(n - kHeader);
                if (off % kOpChunk || p.ack != opdata->size() || off >= opdata->size() ||
                    len != std::min<size_t>(kOpChunk, opdata->size() - off)) continue;
                memcpy(opdata->data() + off, p.inputs, len);
                have[off / kOpChunk] = true;
            } else if (!cfg_.host && p.type == PK_REJECT) {
                *err = tr(S::NetRejected);
                return false;
            }
        }
        if (!cfg_.host && hello_done && std::all_of(have.begin(), have.end(), [](bool b) { return b; })) {
            if (fnv64(*opdata) != want_hash) { *err = tr(S::NetBadData); return false; }
            Packet a{};
            a.magic = kMagic; a.type = PK_OPACK; a.version = kVersion;
            for (int i = 0; i < 3; ++i) link_->send(a, kHeader);
            done = true;
        }
        if (done) break;
        SDL_Delay(5);
    }
    last_rx_ms_ = now_ms();
    snprintf(msg, sizeof msg, "Conectado con %s (retardo %d frames)", link_->peer_str().c_str(), cfg_.delay);
    hooks_.status(msg);
    fprintf(stderr, "[net] %s\n", msg);
    return true;
}

// Sala con código: STUN, servidor de salas y perforación de NAT en un hilo aparte (bloquean),
// mientras este hilo mantiene viva la ventana y muestra el código. Al volver, el rival ya está en
// link_ y el saludo sigue igual que por IP.
bool NetSession::connect_room(uint64_t build_hash, std::string* err) {
    RoomRequest req;
    req.server = cfg_.room_server;
    while (!req.server.empty() && req.server.back() == '/') req.server.pop_back();
    req.create = cfg_.host;
    req.code = cfg_.room_code;
    req.proto = kVersion;
    req.version = cfg_.version;
    req.build = build_hash;
    RoomProgress progress;
    std::atomic<bool> cancel{false}, finished{false};
    RoomResult res;
    HttpFn http = cfg_.room_http ? cfg_.room_http : default_http();
    std::thread worker([&] {
        res = room_connect(link_->socket(), req, http, cancel, progress);
        finished = true;
    });
    int shown = -1;
    while (!finished) {
        bool keep = hooks_.room_wait ? hooks_.room_wait(progress.stage, progress.get_code()) : hooks_.pump_events();
        if (!keep) cancel = true;
        if (progress.stage != shown) {
            shown = progress.stage;
            static const S texts[] = {S::RoomStun, S::RoomContacting, S::RoomWaiting, S::RoomPunching, S::RoomPunching};
            std::string m = tr(texts[std::clamp(shown, 0, 4)]);
            if (shown == RoomProgress::Waiting) m += " " + progress.get_code();
            hooks_.status(m.c_str());
            fprintf(stderr, "[net] %s\n", m.c_str());
        }
        SDL_Delay(10);
    }
    worker.join();
    if (res.err != RoomError::None) { *err = room_error_text(res.err, res.host_version); return false; }
    link_->set_peer(res.peer);
    if (cfg_.host && cfg_.delay < 0) cfg_.delay = auto_delay_frames(res.rtt_ms);
    fprintf(stderr, "[net] rival en %s, ping %d ms\n", res.peer.str().c_str(), res.rtt_ms);
    return true;
}

uint32_t NetSession::local_at(uint64_t f) {
    Slot& s = slot(f);
    return s.frame == f ? s.local : kNeutral;
}

uint32_t NetSession::remote_for(uint64_t f) {
    Slot& s = slot(f);
    if (s.frame == f && s.remote_known) return s.remote;
    if (remote_confirmed_ > 0) {                  // predicción: repetir la última conocida
        Slot& last = slot(remote_confirmed_ - 1);
        if (last.frame == remote_confirmed_ - 1 && last.remote_known) return last.remote;
    }
    return kNeutral;
}

void NetSession::fill_input(uint64_t f, InputFrame& in) {
    uint32_t local = local_at(f), remote = remote_for(f);
    Slot& s = slot(f);
    if (s.frame != f) { s = Slot{}; s.frame = f; }
    s.used = remote;
    if (cfg_.host || cfg_.local_test) { in.p1 = local; in.p2 = remote; }
    else { in.p1 = remote; in.p2 = local; }
    in.test_switch = false;
}

void NetSession::store_remote(uint64_t f, uint32_t v) {
    Slot& s = slot(f);
    if (s.frame != f) { s = Slot{}; s.frame = f; }
    if (!s.remote_known) { s.remote = v; s.remote_known = true; }
    if (f + 1 > remote_latest_) remote_latest_ = f + 1;
    while (slot(remote_confirmed_).frame == remote_confirmed_ && slot(remote_confirmed_).remote_known) ++remote_confirmed_;
}

void NetSession::send_inputs(uint64_t) {
    if (!link_ || !any_sampled_) return;
    Packet p{};
    p.magic = kMagic; p.type = PK_INPUT; p.version = kVersion;
    uint64_t from = std::max<uint64_t>(remote_ack_, sampled_upto_ >= 63 ? sampled_upto_ - 63 : 0);
    uint64_t to = sampled_upto_;
    if (from > to) from = to;
    int count = (int)std::min<uint64_t>(64, to - from + 1);
    p.count = (uint8_t)count;
    p.frame0 = (uint32_t)from;
    for (int i = 0; i < count; ++i) p.inputs[i] = local_at(from + i);
    p.ack = (uint32_t)remote_confirmed_;
    p.hash_frame = last_sent_hash_.frame;
    p.hash = last_sent_hash_.hash;
    link_->send(p, kHeader + count * 4);
}

void NetSession::receive() {
    if (!link_) return;
    Packet p;
    int n;
    while ((n = link_->recv(p)) > 0) {
        if (p.magic != kMagic || p.version != kVersion) continue;
        last_rx_ms_ = now_ms();
        switch (p.type) {
        case PK_HELLO:                              // el invitado no recibió nuestro ACK: repetir
            if (cfg_.host) {
                Packet r{};
                r.magic = kMagic; r.version = kVersion; r.type = PK_HELLO_ACK; r.delay = (uint32_t)cfg_.delay;
                link_->send(r, kHeader);
            }
            break;
        case PK_INPUT:
            if (n < kHeader + p.count * 4) break;
            for (int i = 0; i < p.count; ++i) store_remote((uint64_t)p.frame0 + i, p.inputs[i]);
            if (p.ack > remote_ack_) remote_ack_ = p.ack;
            if (p.hash_frame != ~0ull && p.hash_frame != peer_hash_.frame) peer_hash_ = {p.hash_frame, p.hash};
            break;
        case PK_BYE:
            peer_left_ = true;
            break;
        default: break;
        }
    }
}

void NetSession::check_hashes(uint64_t live) {
    // Una instantánea es definitiva cuando todas las entradas anteriores se verificaron.
    for (uint64_t f = std::max(hashed_upto_, verified_ >= SNAPS ? verified_ - SNAPS + 1 : 0); f <= verified_ && f <= live; ++f) {
        if (f % 60 != 0) continue;
        const Machine::Snapshot& s = snaps_[f % SNAPS];
        if (s.frame != f) continue;
        HashRec r{f, hash_snapshot(s)};
        my_hashes_[(f / 60) % 8] = r;
        last_sent_hash_ = r;
        if (f % 600 == 0) fprintf(stderr, "[net] hash confirmado frame %llu = %016llx\n", (unsigned long long)f, (unsigned long long)r.hash);
    }
    hashed_upto_ = verified_ + 1;
    if (peer_hash_.frame != ~0ull && desync_frame_ == ~0ull) {
        const HashRec& mine = my_hashes_[(peer_hash_.frame / 60) % 8];
        if (mine.frame == peer_hash_.frame && mine.hash != peer_hash_.hash) {
            desync_frame_ = mine.frame;
            fprintf(stderr, "[net] ¡DESINCRONIZACIÓN! en el frame %llu (hash %016llx vs %016llx)\n",
                    (unsigned long long)mine.frame, (unsigned long long)mine.hash, (unsigned long long)peer_hash_.hash);
            hooks_.status("DESINCRONIZADO: la partida ya no es la misma en los dos equipos");
        } else if (mine.frame == peer_hash_.frame && mine.frame > last_ok_hash_) {
            last_ok_hash_ = mine.frame;
        }
    }
}

FrameAction NetSession::on_vblank(Machine& m, const uint16_t* fb, InputFrame& in) {
    const uint64_t F = m.frame();
    if (!started_) {
        // Arranque: los frames [F, F+D) usan entradas neutras en los dos lados.
        started_ = true;
        start_frame_ = F;
        live_ = F;
        for (uint64_t f = F; f < F + (uint64_t)cfg_.delay; ++f) {
            Slot& s = slot(f);
            s = Slot{}; s.frame = f; s.remote_known = true;
        }
        remote_confirmed_ = F + (uint64_t)cfg_.delay;
        remote_latest_ = remote_confirmed_;
        verified_ = F;
        hashed_upto_ = F;
        last_rx_ms_ = now_ms();
    }

    // ------------------------------------------------ re-simulación (sin imagen ni sonido)
    if (F < live_) {
        m.snapshot(snaps_[F % SNAPS]);
        fill_input(F, in);
        hooks_.audio(false);
        ++resim_frames_;
        return FrameAction::Redirect;
    }

    // ------------------------------------------------ frame real
    hooks_.audio(!just_resimmed_);              // tras re-simular, el audio pendiente es de la re-simulación
    const uint64_t D = (uint64_t)cfg_.delay;
    // Esperar el turno del cuadro ANTES de leer la entrada local: la pulsación sale fresca (no
    // envejece durante la espera). Tras un rollback ya se esperó por este cuadro.
    if (!just_resimmed_) {
        // Si vamos por delante del rival, frenar un poco para que no tenga que esperar siempre él.
        double extra = 0;
        if (link_ && remote_latest_ > 0) {
            int64_t remote_live = (int64_t)remote_latest_ - 1 - (int64_t)D;
            int64_t ahead = (int64_t)F - remote_live;
            if (ahead > 2) extra = std::min(0.5, 0.1 * (double)(ahead - 2));
        }
        hooks_.pace(extra);
    }
    just_resimmed_ = false;
    if (!hooks_.pump_events()) return FrameAction::Quit;

    if (!any_sampled_ || sampled_upto_ < F + D) {
        Slot& s = slot(F + D);
        if (s.frame != F + D) { s = Slot{}; s.frame = F + D; }
        s.local = hooks_.local_input(0, F + D);
        if (cfg_.local_test) store_remote(F + D, hooks_.local_input(1, F + D));
        sampled_upto_ = F + D;
        any_sampled_ = true;
    }

    uint64_t last_send = 0;
    for (;;) {
        receive();
        if (now_ms() - last_send >= 8) { send_inputs(F); last_send = now_ms(); }
        if (peer_left_) { hooks_.status("El rival salió de la partida"); fprintf(stderr, "[net] el rival salió\n"); return FrameAction::Quit; }

        // ¿alguna predicción falló?
        uint64_t miss = ~0ull;
        while (verified_ < F) {
            Slot& s = slot(verified_);
            if (s.frame != verified_ || !s.remote_known) break;
            if (s.used != s.remote) { miss = verified_; break; }
            ++verified_;
        }
        if (miss == ~0ull && cfg_.local_test && cfg_.forced_rollback > 0 && F % 7 == 0 &&
            F >= start_frame_ + (uint64_t)cfg_.forced_rollback + 1 && F != last_forced_) {
            last_forced_ = F;
            miss = F - (uint64_t)cfg_.forced_rollback;          // prueba: retroceder aunque no haga falta
        }
        if (miss != ~0ull) {
            const Machine::Snapshot& s = snaps_[miss % SNAPS];
            if (s.frame != miss) {
                fprintf(stderr, "[net] sin instantánea para el frame %llu (rollback demasiado largo)\n", (unsigned long long)miss);
                return FrameAction::Quit;
            }
            m.request_restore(&s);
            fill_input(miss, in);
            ++rollbacks_;
            just_resimmed_ = true;
            return FrameAction::Rollback;
        }

        // ¿demasiados frames sin confirmar? esperar al rival
        if (F + 1 > remote_confirmed_ + (uint64_t)cfg_.max_rollback) {
            if (now_ms() - last_rx_ms_ > 10000) {
                hooks_.status("Se perdió la conexión con el rival");
                fprintf(stderr, "[net] sin noticias del rival en 10 s\n");
                return FrameAction::Quit;
            }
            if (!hooks_.pump_events()) return FrameAction::Quit;
            SDL_Delay(1);
            continue;
        }
        break;
    }

    m.snapshot(snaps_[F % SNAPS]);
    fill_input(F, in);
    check_hashes(F);
    hooks_.present(fb);
    live_ = F + 1;
    return FrameAction::Redirect;
}
