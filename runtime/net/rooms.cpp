#include "net/rooms.h"
#include "net/stun.h"
#include "ui/strings.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <random>
#include <thread>

namespace {
const char kAlphabet[] = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";

uint64_t now_ms() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

uint64_t random64() {
    static std::random_device rd;
    return ((uint64_t)rd() << 32) ^ rd();
}

// Paquete de la perforación. No se confunde con los del juego (otro "magic").
constexpr uint32_t kPunchMagic = 0x5031494Bu;      // "KI1P"
enum : uint8_t { PUNCH = 1, PUNCH_ACK = 2 };
#pragma pack(push, 1)
struct PunchPacket {
    uint32_t magic;
    uint8_t type;
    uint8_t heard;          // 1: ya me llegan tus paquetes
    uint16_t zero;
    uint32_t sender;        // id al azar de cada lado (ignorar los propios si se rebotan)
    uint64_t nonce;         // del código de sala
    uint64_t t;             // PUNCH: hora del que lo manda; ACK: la del PUNCH que contesta (ping)
};
#pragma pack(pop)
}  // namespace

std::string room_code_normalize(const std::string& s) {
    std::string c;
    for (char ch : s) {
        if (ch == ' ' || ch == '-' || ch == '\t') continue;
        ch = (char)toupper((unsigned char)ch);
        if (!strchr(kAlphabet, ch) || ch == 0) return "";
        c += ch;
    }
    return c.size() == 6 ? c : "";
}

std::string room_code_pretty(const std::string& code) {
    return code.size() == 6 ? code.substr(0, 3) + "-" + code.substr(3) : code;
}

int auto_delay_frames(int rtt_ms) {
    if (rtt_ms < 0) return 2;
    const double frame_ms = 1000.0 / 58.98;
    return std::clamp((int)std::ceil(rtt_ms / 2.0 / frame_ms), 2, 8);
}

std::string room_player_json(int proto, const std::string& version, uint64_t build, const std::string& pub, const std::string& local) {
    char hex[17];
    snprintf(hex, sizeof hex, "%016llx", (unsigned long long)build);
    nlohmann::json j = {{"proto", proto}, {"version", version}, {"build", hex}, {"local", local}};
    if (!pub.empty()) j["public"] = pub;
    return j.dump();
}

RoomError room_error_from(int status, const std::string& body, std::string* host_version) {
    auto j = nlohmann::json::parse(body, nullptr, false);
    std::string e = j.is_object() && j.contains("error") && j["error"].is_string() ? j["error"].get<std::string>() : "";
    if (host_version && j.is_object() && j.contains("host_version") && j["host_version"].is_string()) *host_version = j["host_version"];
    if (status == 404) return RoomError::NotFound;
    if (status == 429) return RoomError::TooMany;
    if (status == 409) {
        if (e == "full") return RoomError::Full;
        if (e == "protocol") return RoomError::Protocol;
        if (e == "version") return RoomError::Version;
        if (e == "build") return RoomError::Build;
    }
    if (status >= 500 || status == 0) return RoomError::ServerDown;
    return RoomError::BadReply;
}

std::string room_error_text(RoomError e, const std::string& host_version) {
    switch (e) {
    case RoomError::None: return "";
    case RoomError::NoServer: return tr(S::RoomNoServer);
    case RoomError::ServerDown: return tr(S::RoomServerDown);
    case RoomError::BadCode: return tr(S::RoomBadCode);
    case RoomError::NotFound: return tr(S::RoomNotFound);
    case RoomError::Full: return tr(S::RoomFull);
    case RoomError::Protocol:
    case RoomError::Version: return fmt(S::RoomVersion, host_version.empty() ? "?" : host_version);
    case RoomError::Build: return tr(S::RoomBuild);
    case RoomError::TooMany: return tr(S::RoomTooMany);
    case RoomError::BadReply: return tr(S::RoomServerDown);
    case RoomError::NoPunch: return tr(S::RoomNoPunch);
    case RoomError::Cancelled: return tr(S::NetCancelled);
    }
    return "";
}

HttpFn default_http() {
    return [](const std::string& m, const std::string& u, const std::string& b, const std::string& t, HttpResponse* o) {
        return http_request(m, u, b, t, o, 5000);
    };
}

uint64_t room_nonce(const std::string& code) {
    uint64_t h = 1469598103934665603ull;
    for (char c : "ki1-sala:" + code) h = (h ^ (uint8_t)c) * 1099511628211ull;
    return h;
}

// ------------------------------------------------------------------ STUN
bool stun_query(UdpSocket& sock, const std::vector<std::string>& servers, int timeout_ms, const std::atomic<bool>& cancel,
                UdpAddr* pub) {
    std::vector<UdpAddr> to;
    for (const std::string& s : servers) {
        size_t c = s.rfind(':');
        UdpAddr a;
        if (c != std::string::npos && udp_resolve(s.substr(0, c), (uint16_t)atoi(s.c_str() + c + 1), &a)) to.push_back(a);
    }
    if (to.empty()) return false;
    uint8_t txid[12];
    for (int i = 0; i < 12; ++i) txid[i] = (uint8_t)random64();
    std::vector<uint8_t> req = stun_binding_request(txid);
    const uint64_t t0 = now_ms();
    uint64_t last = 0;
    while (now_ms() - t0 < (uint64_t)timeout_ms && !cancel) {
        if (last == 0 || now_ms() - last >= 300) {
            for (const UdpAddr& a : to) sock.send_to(a, req.data(), (int)req.size());
            last = now_ms();
        }
        uint8_t buf[600];
        int n;
        while ((n = sock.recv_from(buf, sizeof buf, nullptr)) > 0) {
            uint32_t ip; uint16_t port;
            if (stun_parse_response(buf, (size_t)n, txid, &ip, &port)) { *pub = UdpAddr::make(ip, port); return true; }
        }
        nap(5);
    }
    return false;
}

// ------------------------------------------------------------------ perforación de NAT
PunchResult nat_punch(UdpSocket& sock, const std::vector<UdpAddr>& candidates, uint64_t nonce, int timeout_ms,
                      const std::atomic<bool>& cancel) {
    PunchResult r;
    const uint32_t me = (uint32_t)random64();
    UdpAddr heard_from;               // de dónde nos llega el rival
    bool they_hear_us = false;
    const uint64_t t0 = now_ms();
    uint64_t last = 0;
    auto packet = [&](uint8_t type, uint64_t t) {
        PunchPacket p{};
        p.magic = kPunchMagic; p.type = type; p.heard = heard_from.valid() ? 1 : 0;
        p.sender = me; p.nonce = nonce; p.t = t;
        return p;
    };
    while (now_ms() - t0 < (uint64_t)timeout_ms && !cancel) {
        uint64_t t = now_ms();
        if (last == 0 || t - last >= 100) {
            PunchPacket p = packet(PUNCH, t);
            // Una vez que el rival contesta por una dirección, solo esa.
            if (heard_from.valid()) sock.send_to(heard_from, &p, sizeof p);
            else for (const UdpAddr& a : candidates) sock.send_to(a, &p, sizeof p);
            last = t;
        }
        PunchPacket in;
        UdpAddr from;
        int n;
        while ((n = sock.recv_from(&in, sizeof in, &from)) > 0) {
            if (n != (int)sizeof in || in.magic != kPunchMagic || in.nonce != nonce || in.sender == me) continue;
            if (!heard_from.valid()) heard_from = from;
            else if (from != heard_from) continue;
            if (in.heard) they_hear_us = true;
            if (in.type == PUNCH) {
                PunchPacket a = packet(PUNCH_ACK, in.t);
                sock.send_to(from, &a, sizeof a);
            } else if (in.type == PUNCH_ACK) {
                int rtt = (int)(now_ms() - in.t);
                if (rtt >= 0 && (r.rtt_ms < 0 || rtt < r.rtt_ms)) r.rtt_ms = rtt;
                they_hear_us = true;            // un ACK prueba que nuestro PUNCH llegó
            }
        }
        if (heard_from.valid() && they_hear_us) {
            // Unos paquetes más con heard=1 para que el otro lado también termine.
            for (int i = 0; i < 4; ++i) {
                PunchPacket p = packet(PUNCH, now_ms());
                sock.send_to(heard_from, &p, sizeof p);
                nap(30);
            }
            r.ok = true;
            r.peer = heard_from;
            return r;
        }
        nap(5);
    }
    // Sin confirmación pero el rival nos llega: se intenta igual (el saludo del juego lo comprueba).
    if (heard_from.valid() && !cancel) { r.ok = true; r.peer = heard_from; }
    return r;
}

// ------------------------------------------------------------------ todo junto
RoomResult room_connect(UdpSocket& sock, const RoomRequest& req, const HttpFn& http, const std::atomic<bool>& cancel,
                        RoomProgress& progress) {
    RoomResult res;
    auto fail = [&](RoomError e) { res.err = cancel ? RoomError::Cancelled : e; return res; };
    if (req.server.empty()) return fail(RoomError::NoServer);
    std::string code;
    if (!req.create) {
        code = room_code_normalize(req.code);
        if (code.empty()) return fail(RoomError::BadCode);
    }

    progress.stage = RoomProgress::Stun;
    UdpAddr pub;
    stun_query(sock, req.stun, req.stun_ms, cancel, &pub);     // sin STUN, el servidor usa la IP de la petición
    if (cancel) return fail(RoomError::Cancelled);
    uint32_t lip = udp_local_ip();
    UdpAddr local = UdpAddr::make(lip ? lip : 0x7F000001u, sock.local_port());
    std::string body = room_player_json(req.proto, req.version, req.build, pub.valid() ? pub.str() : "", local.str());

    progress.stage = RoomProgress::Contacting;
    HttpResponse r;
    nlohmann::json peer;
    if (req.create) {
        if (!http("POST", req.server + "/v1/rooms", body, "", &r)) return fail(RoomError::ServerDown);
        if (r.status != 201) return fail(room_error_from(r.status, r.body, &res.host_version));
        auto j = nlohmann::json::parse(r.body, nullptr, false);
        if (!j.is_object() || !j.contains("code") || !j["code"].is_string() || !j.contains("token") || !j["token"].is_string())
            return fail(RoomError::BadReply);
        code = room_code_normalize(j["code"].get<std::string>());
        std::string token = j["token"];
        if (code.empty()) return fail(RoomError::BadReply);
        {
            std::lock_guard<std::mutex> l(progress.mu);
            progress.code = room_code_pretty(code);
        }
        progress.stage = RoomProgress::Waiting;
        // Hasta que alguien se una (la sala caduca sola a los 10 minutos: entonces 404).
        int failures = 0;
        for (;;) {
            if (cancel) {
                http("DELETE", req.server + "/v1/rooms/" + code, "", token, &r);
                return fail(RoomError::Cancelled);
            }
            if (!http("GET", req.server + "/v1/rooms/" + code + "/peer", "", token, &r)) {
                if (++failures >= 6) return fail(RoomError::ServerDown);   // ~30 s sin respuesta
            } else {
                failures = 0;
                if (r.status == 200) {
                    auto pj = nlohmann::json::parse(r.body, nullptr, false);
                    if (!pj.is_object() || !pj.contains("peer")) return fail(RoomError::BadReply);
                    peer = pj["peer"];
                    break;
                }
                if (r.status != 202) return fail(room_error_from(r.status, r.body, nullptr));
            }
            for (int w = 0; w < req.poll_ms && !cancel; w += 20) nap(20);
        }
        http("DELETE", req.server + "/v1/rooms/" + code, "", token, &r);    // ya no hace falta
    } else {
        if (!http("POST", req.server + "/v1/rooms/" + code + "/join", body, "", &r)) return fail(RoomError::ServerDown);
        if (r.status != 200) return fail(room_error_from(r.status, r.body, &res.host_version));
        auto j = nlohmann::json::parse(r.body, nullptr, false);
        if (!j.is_object() || !j.contains("peer")) return fail(RoomError::BadReply);
        peer = j["peer"];
    }

    // Direcciones del rival: la pública y la de su casa (si están en la misma red).
    std::vector<UdpAddr> cand;
    for (const char* k : {"public", "local"}) {
        UdpAddr a;
        if (peer.is_object() && peer.contains(k) && peer[k].is_string() && UdpAddr::parse(peer[k].get<std::string>(), &a) &&
            a.ip() != 0 && std::find(cand.begin(), cand.end(), a) == cand.end())
            cand.push_back(a);
    }
    if (cand.empty()) return fail(RoomError::BadReply);

    progress.stage = RoomProgress::Punching;
    PunchResult p = nat_punch(sock, cand, room_nonce(code), req.punch_ms, cancel);
    if (!p.ok) return fail(RoomError::NoPunch);
    res.peer = p.peer;
    res.rtt_ms = p.rtt_ms;
    progress.stage = RoomProgress::Done;
    return res;
}
