// Online con código de sala (hito 3): piezas de runtime/net/ sin internet. La perforación y
// room_connect se prueban por localhost con un servidor de salas falso en memoria.
#include "test_main.h"
#include "net/rooms.h"
#include "net/stun.h"
#include "net/udp.h"
#include <nlohmann/json.hpp>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

TEST(room_code_normalize_and_pretty) {
    CHECK(room_code_normalize("k7q-m2x") == "K7QM2X");
    CHECK(room_code_normalize(" K7Q M2X ") == "K7QM2X");
    CHECK(room_code_normalize("K7QM2") == "");            // corto
    CHECK(room_code_normalize("K7QM2XX") == "");          // largo
    CHECK(room_code_normalize("K7QM0X") == "");           // 0 no está en el alfabeto (se confunde con O)
    CHECK(room_code_normalize("K7QMIX") == "");           // I tampoco
    CHECK(room_code_pretty("K7QM2X") == "K7Q-M2X");
}

TEST(auto_delay_from_ping) {
    CHECK(auto_delay_frames(-1) == 2);                     // sin ping medido
    CHECK(auto_delay_frames(10) == 2);                     // misma ciudad: mínimo 2
    CHECK(auto_delay_frames(100) == 3);                    // 50 ms de ida = 2,95 cuadros -> 3
    CHECK(auto_delay_frames(160) == 5);
    CHECK(auto_delay_frames(2000) == 8);                   // tope
}

TEST(room_player_json_fields) {
    auto j = nlohmann::json::parse(room_player_json(3, "0.3.0", 0x0123456789abcdefull, "", "192.168.1.5:50000"));
    CHECK(j["proto"] == 3 && j["version"] == "0.3.0" && j["build"] == "0123456789abcdef");
    CHECK(j["local"] == "192.168.1.5:50000" && !j.contains("public"));
    j = nlohmann::json::parse(room_player_json(3, "0.3.0", 1, "203.0.113.7:4000", "10.0.0.2:4000"));
    CHECK(j["public"] == "203.0.113.7:4000");
}

TEST(room_errors_say_who_differs) {
    std::string hv;
    CHECK(room_error_from(404, "{\"error\":\"not_found\"}", &hv) == RoomError::NotFound);
    CHECK(room_error_from(409, "{\"error\":\"full\"}", &hv) == RoomError::Full);
    CHECK(room_error_from(409, "{\"error\":\"version\",\"host_version\":\"0.2.0\"}", &hv) == RoomError::Version && hv == "0.2.0");
    CHECK(room_error_text(RoomError::Version, hv).find("0.2.0") != std::string::npos);
    CHECK(room_error_from(409, "{\"error\":\"build\"}", &hv) == RoomError::Build);
    CHECK(room_error_from(429, "{}", &hv) == RoomError::TooMany);
    CHECK(room_error_from(503, "", &hv) == RoomError::ServerDown);
    CHECK(room_error_from(400, "basura", &hv) == RoomError::BadReply);
    for (RoomError e : {RoomError::NoServer, RoomError::NotFound, RoomError::Build, RoomError::NoPunch}) CHECK(!room_error_text(e, "").empty());
}

TEST(stun_parses_xor_mapped_address) {
    uint8_t tx[12];
    for (int i = 0; i < 12; ++i) tx[i] = (uint8_t)(i * 7 + 1);
    std::vector<uint8_t> req = stun_binding_request(tx);
    CHECK(req.size() == 20 && stun_looks_like(req.data(), req.size()));
    // Respuesta: 203.0.113.7:54321 con XOR-MAPPED-ADDRESS.
    uint8_t r[32] = {0x01, 0x01, 0x00, 0x0C, 0x21, 0x12, 0xA4, 0x42};
    memcpy(r + 8, tx, 12);
    const uint32_t ip = (203u << 24) | (113u << 8) | 7u;
    const uint16_t port = 54321;
    uint8_t* a = r + 20;
    a[0] = 0x00; a[1] = 0x20; a[2] = 0x00; a[3] = 0x08;
    a[4] = 0; a[5] = 0x01;
    uint16_t xp = port ^ 0x2112;
    a[6] = (uint8_t)(xp >> 8); a[7] = (uint8_t)xp;
    uint32_t xi = ip ^ kStunCookie;
    a[8] = (uint8_t)(xi >> 24); a[9] = (uint8_t)(xi >> 16); a[10] = (uint8_t)(xi >> 8); a[11] = (uint8_t)xi;
    uint32_t got_ip = 0; uint16_t got_port = 0;
    CHECK(stun_parse_response(r, sizeof r, tx, &got_ip, &got_port));
    CHECK(got_ip == ip && got_port == port);
    tx[0] ^= 1;                                            // otra transacción: se ignora
    CHECK(!stun_parse_response(r, sizeof r, tx, &got_ip, &got_port));
}

TEST(udp_addr_parse) {
    UdpAddr a;
    CHECK(UdpAddr::parse("192.168.1.20:7845", &a) && a.str() == "192.168.1.20:7845");
    CHECK(!UdpAddr::parse("192.168.1.300:7845", &a));
    CHECK(!UdpAddr::parse("host:7845", &a));
    CHECK(!UdpAddr::parse("1.2.3.4", &a));
}

static void open_pair(UdpSocket& a, UdpSocket& b) {
    std::string err;
    if (!a.open(0, &err) || !b.open(0, &err)) SKIP("no se pudo abrir UDP en localhost: " + err);
}

TEST(nat_punch_over_localhost) {
    UdpSocket a, b;
    open_pair(a, b);
    UdpAddr to_a = UdpAddr::make(0x7F000001u, a.local_port()), to_b = UdpAddr::make(0x7F000001u, b.local_port());
    UdpAddr nowhere = UdpAddr::make(0x7F000001u, 9);       // una dirección que no contesta no estorba
    std::atomic<bool> cancel{false};
    const uint64_t nonce = room_nonce("K7QM2X");
    PunchResult ra, rb;
    std::thread t([&] { rb = nat_punch(b, {nowhere, to_a}, nonce, 5000, cancel); });
    ra = nat_punch(a, {to_b, nowhere}, nonce, 5000, cancel);
    t.join();
    CHECK(ra.ok && rb.ok);
    CHECK(ra.peer == to_b && rb.peer == to_a);
    CHECK(ra.rtt_ms >= 0 || rb.rtt_ms >= 0);
}

TEST(nat_punch_ignores_other_rooms) {
    UdpSocket a, b;
    open_pair(a, b);
    std::atomic<bool> cancel{false};
    PunchResult ra, rb;
    std::thread t([&] { rb = nat_punch(b, {UdpAddr::make(0x7F000001u, a.local_port())}, room_nonce("AAAAAA"), 700, cancel); });
    ra = nat_punch(a, {UdpAddr::make(0x7F000001u, b.local_port())}, room_nonce("BBBBBB"), 700, cancel);
    t.join();
    CHECK(!ra.ok && !rb.ok);
}

// Servidor de salas falso con las mismas reglas que server/src/logic.js (lo justo para la prueba).
struct FakeRooms {
    std::mutex mu;
    struct Room { std::string host_token, guest_token; nlohmann::json host, guest; };
    std::map<std::string, Room> rooms;
    int created = 0;
    static nlohmann::json addr(const nlohmann::json& p) {
        nlohmann::json a = {{"local", p["local"]}};
        a["public"] = p.contains("public") ? p["public"] : nlohmann::json("127.0.0.1:" + p["local"].get<std::string>().substr(p["local"].get<std::string>().rfind(':') + 1));
        return a;
    }
    HttpFn fn() {
        return [this](const std::string& m, const std::string& url, const std::string& body, const std::string& bearer, HttpResponse* out) {
            std::lock_guard<std::mutex> l(mu);
            std::string path = url.substr(url.find("/v1/"));
            auto reply = [&](int st, const nlohmann::json& j) { out->status = st; out->body = j.dump(); return true; };
            if (m == "POST" && path == "/v1/rooms") {
                std::string code = "K7QM2X";
                rooms[code] = Room{"tokhost", "", nlohmann::json::parse(body), nullptr};
                ++created;
                return reply(201, {{"code", code}, {"token", "tokhost"}, {"expires_in", 600}});
            }
            std::string code = path.substr(10, 6);            // "/v1/rooms/" + código
            auto it = rooms.find(code);
            if (it == rooms.end()) return reply(404, {{"error", "not_found"}});
            Room& r = it->second;
            if (m == "POST") {
                auto g = nlohmann::json::parse(body);
                if (!r.guest.is_null()) return reply(409, {{"error", "full"}});
                if (g["version"] != r.host["version"]) return reply(409, {{"error", "version"}, {"host_version", r.host["version"]}});
                if (g["build"] != r.host["build"]) return reply(409, {{"error", "build"}});
                r.guest = g; r.guest_token = "tokguest";
                return reply(200, {{"token", "tokguest"}, {"peer", addr(r.host)}});
            }
            if (m == "GET") {
                if (bearer != r.host_token) return reply(403, {{"error", "forbidden"}});
                if (r.guest.is_null()) return reply(202, {{"waiting", true}});
                return reply(200, {{"peer", addr(r.guest)}});
            }
            if (m == "DELETE") { rooms.erase(it); out->status = 204; out->body.clear(); return true; }
            return reply(400, {{"error", "bad_request"}});
        };
    }
};

TEST(room_connect_host_and_guest_find_each_other) {
    UdpSocket hs, gs;
    open_pair(hs, gs);
    FakeRooms srv;
    RoomRequest base;
    base.server = "http://salas.test";
    base.proto = 3; base.version = "0.3.0"; base.build = 42;
    base.stun.clear();                                      // sin internet: sin STUN
    base.poll_ms = 50; base.punch_ms = 5000;
    std::atomic<bool> cancel{false};
    RoomProgress hp, gp;
    RoomResult hr, gr;
    std::thread host([&] { RoomRequest r = base; r.create = true; hr = room_connect(hs, r, srv.fn(), cancel, hp); });
    for (int i = 0; i < 200 && hp.get_code().empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(hp.get_code() == "K7Q-M2X");
    RoomRequest g = base;
    g.create = false;
    g.code = "k7q-m2x";                                    // como lo escribiría alguien
    gr = room_connect(gs, g, srv.fn(), cancel, gp);
    host.join();
    CHECK(hr.err == RoomError::None && gr.err == RoomError::None);
    CHECK(hr.peer.valid() && hr.peer.port() == gs.local_port());
    CHECK(gr.peer.valid() && gr.peer.port() == hs.local_port());
    CHECK(srv.rooms.empty());                               // el anfitrión borró la sala al encontrar rival
}

TEST(room_connect_reports_version_mismatch) {
    UdpSocket hs, gs;
    open_pair(hs, gs);
    FakeRooms srv;
    srv.rooms["K7QM2X"] = FakeRooms::Room{"tokhost", "", nlohmann::json::parse(room_player_json(3, "0.2.0", 42, "", "127.0.0.1:1000")), nullptr};
    RoomRequest g;
    g.server = "http://salas.test"; g.create = false; g.code = "K7QM2X";
    g.proto = 3; g.version = "0.3.0"; g.build = 42; g.stun.clear();
    std::atomic<bool> cancel{false};
    RoomProgress p;
    RoomResult r = room_connect(gs, g, srv.fn(), cancel, p);
    CHECK(r.err == RoomError::Version && r.host_version == "0.2.0");
    g.code = "ZZZZZZ";
    CHECK(room_connect(gs, g, srv.fn(), cancel, p).err == RoomError::NotFound);
    g.code = "nope";
    CHECK(room_connect(gs, g, srv.fn(), cancel, p).err == RoomError::BadCode);
    g.server.clear();
    CHECK(room_connect(gs, g, srv.fn(), cancel, p).err == RoomError::NoServer);
}

TEST(room_connect_host_cancel_deletes_room) {
    UdpSocket hs;
    std::string err;
    if (!hs.open(0, &err)) SKIP("sin UDP");
    FakeRooms srv;
    RoomRequest r;
    r.server = "http://salas.test"; r.create = true; r.proto = 3; r.version = "0.3.0"; r.build = 1;
    r.stun.clear(); r.poll_ms = 30;
    std::atomic<bool> cancel{false};
    RoomProgress p;
    RoomResult res;
    std::thread t([&] { res = room_connect(hs, r, srv.fn(), cancel, p); });
    for (int i = 0; i < 200 && p.stage != RoomProgress::Waiting; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    cancel = true;
    t.join();
    CHECK(res.err == RoomError::Cancelled);
    CHECK(srv.created == 1 && srv.rooms.empty());
}
