// udp.h — socket UDP/IPv4 sin bloqueo, el mismo en Windows y en el resto. Lo usan el online
// (netplay.cpp), el STUN y la perforación de NAT de las salas (rooms.cpp).
#pragma once
#include <cstdint>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

// Dirección IPv4 + puerto, en orden de red como sockaddr_in.
struct UdpAddr {
    sockaddr_in sa{};
    bool valid() const { return sa.sin_family == AF_INET; }
    uint32_t ip() const { return ntohl(sa.sin_addr.s_addr); }      // orden de máquina
    uint16_t port() const { return ntohs(sa.sin_port); }
    bool operator==(const UdpAddr& o) const {
        return valid() == o.valid() && sa.sin_addr.s_addr == o.sa.sin_addr.s_addr && sa.sin_port == o.sa.sin_port;
    }
    bool operator!=(const UdpAddr& o) const { return !(*this == o); }
    std::string str() const;                                           // "1.2.3.4:5678"
    static UdpAddr make(uint32_t ip_host_order, uint16_t port);
    // "1.2.3.4:5678" (sin nombres). false si no vale.
    static bool parse(const std::string& s, UdpAddr* out);
};

// Resuelve un nombre (o IP) a IPv4. Puede tardar (DNS): no llamarlo en el hilo de la ventana.
bool udp_resolve(const std::string& host, uint16_t port, UdpAddr* out);

// IP de esta máquina en su red local (la de la interfaz que sale a internet), sin mandar nada.
// 0 si no se pudo saber.
uint32_t udp_local_ip();

class UdpSocket {
public:
    UdpSocket() = default;
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;
    ~UdpSocket() { close(); }
    // port 0: el sistema elige uno. false + *err (sin traducir) si falla.
    bool open(uint16_t port, std::string* err);
    void close();
    bool is_open() const;
    uint16_t local_port() const;
    void send_to(const UdpAddr& to, const void* data, int len);
    // Un paquete si hay (sin esperar): su tamaño y el remitente. -1 si no hay nada.
    int recv_from(void* buf, int cap, UdpAddr* from);

private:
#ifdef _WIN32
    SOCKET s_ = INVALID_SOCKET;
#else
    int s_ = -1;
#endif
};
