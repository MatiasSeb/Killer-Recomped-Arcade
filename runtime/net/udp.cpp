#include "net/udp.h"
#include <cstdio>
#include <cstring>

#ifdef _WIN32
typedef int socklen_t;
#else
#include <fcntl.h>
#include <netdb.h>
#include <unistd.h>
#define INVALID_SOCKET (-1)
#define closesocket ::close
#endif

static bool net_init() {
#ifdef _WIN32
    static bool wsa = false;
    if (!wsa) { WSADATA d; if (WSAStartup(MAKEWORD(2, 2), &d) != 0) return false; wsa = true; }
#endif
    return true;
}

std::string UdpAddr::str() const {
    if (!valid()) return "-";
    char b[32];
    uint32_t i = ip();
    snprintf(b, sizeof b, "%u.%u.%u.%u:%u", i >> 24, (i >> 16) & 255, (i >> 8) & 255, i & 255, (unsigned)port());
    return b;
}

UdpAddr UdpAddr::make(uint32_t ip_host_order, uint16_t port) {
    UdpAddr a;
    a.sa.sin_family = AF_INET;
    a.sa.sin_addr.s_addr = htonl(ip_host_order);
    a.sa.sin_port = htons(port);
    return a;
}

bool UdpAddr::parse(const std::string& s, UdpAddr* out) {
    unsigned a, b, c, d, p;
    char tail;
    if (sscanf(s.c_str(), "%u.%u.%u.%u:%u%c", &a, &b, &c, &d, &p, &tail) != 5) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255 || p == 0 || p > 65535) return false;
    *out = make((a << 24) | (b << 16) | (c << 8) | d, (uint16_t)p);
    return true;
}

bool udp_resolve(const std::string& host, uint16_t port, UdpAddr* out) {
    if (!net_init()) return false;
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) return false;
    memcpy(&out->sa, res->ai_addr, sizeof out->sa);
    freeaddrinfo(res);
    return true;
}

uint32_t udp_local_ip() {
    if (!net_init()) return 0;
    // "Conectar" un socket UDP no manda nada: solo elige la interfaz por la que saldría.
    auto s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    UdpAddr probe = UdpAddr::make(0x08080808u, 53);           // 8.8.8.8: cualquier IP pública sirve
    uint32_t ip = 0;
    if (connect(s, (const sockaddr*)&probe.sa, sizeof probe.sa) == 0) {
        sockaddr_in me{};
        socklen_t l = sizeof me;
        if (getsockname(s, (sockaddr*)&me, &l) == 0) ip = ntohl(me.sin_addr.s_addr);
    }
    closesocket(s);
    return ip;
}

bool UdpSocket::open(uint16_t port, std::string* err) {
    close();
    if (!net_init()) { *err = "WSAStartup"; return false; }
    s_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_ == INVALID_SOCKET) { *err = "socket"; return false; }
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(port);
    if (bind(s_, (sockaddr*)&a, sizeof a) != 0) { close(); *err = "bind"; return false; }
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(s_, FIONBIO, &nb);
    // Sin esto, un ICMP "puerto inalcanzable" (el rival aún no abrió su NAT) hace fallar el
    // siguiente recvfrom con WSAECONNRESET.
    BOOL off = FALSE;
    DWORD ret = 0;
    WSAIoctl(s_, _WSAIOW(IOC_VENDOR, 12) /* SIO_UDP_CONNRESET */, &off, sizeof off, nullptr, 0, &ret, nullptr, nullptr);
#else
    fcntl(s_, F_SETFL, O_NONBLOCK);
#endif
    return true;
}

void UdpSocket::close() {
    if (s_ != INVALID_SOCKET) { closesocket(s_); s_ = INVALID_SOCKET; }
}

bool UdpSocket::is_open() const { return s_ != INVALID_SOCKET; }

uint16_t UdpSocket::local_port() const {
    sockaddr_in me{};
    socklen_t l = sizeof me;
    if (s_ == INVALID_SOCKET || getsockname(s_, (sockaddr*)&me, &l) != 0) return 0;
    return ntohs(me.sin_port);
}

void UdpSocket::send_to(const UdpAddr& to, const void* data, int len) {
    if (s_ == INVALID_SOCKET || !to.valid()) return;
    sendto(s_, (const char*)data, len, 0, (const sockaddr*)&to.sa, sizeof to.sa);
}

int UdpSocket::recv_from(void* buf, int cap, UdpAddr* from) {
    if (s_ == INVALID_SOCKET) return -1;
    sockaddr_in f{};
    socklen_t fl = sizeof f;
    int n = (int)recvfrom(s_, (char*)buf, cap, 0, (sockaddr*)&f, &fl);
    if (n < 0) return -1;
    if (from) from->sa = f;
    return n;
}
