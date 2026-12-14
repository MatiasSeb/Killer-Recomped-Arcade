#include "net/http.h"
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#else
#include <cctype>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

static constexpr size_t kMaxBody = 64 * 1024;

bool split_url(const std::string& url, bool* tls, std::string* host, int* port, std::string* path) {
    size_t p;
    if (url.rfind("https://", 0) == 0) { *tls = true; p = 8; }
    else if (url.rfind("http://", 0) == 0) { *tls = false; p = 7; }
    else return false;
    size_t slash = url.find('/', p);
    std::string hp = url.substr(p, slash == std::string::npos ? std::string::npos : slash - p);
    *path = slash == std::string::npos ? "/" : url.substr(slash);
    size_t colon = hp.rfind(':');
    *port = *tls ? 443 : 80;
    if (colon != std::string::npos) {
        int v = atoi(hp.c_str() + colon + 1);
        if (v <= 0 || v > 65535) return false;
        *port = v;
        hp = hp.substr(0, colon);
    }
    if (hp.empty() || hp.find_first_of("@ ") != std::string::npos) return false;
    *host = hp;
    return true;
}

#ifdef _WIN32
static std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

bool http_request(const std::string& method, const std::string& url, const std::string& body,
                  const std::string& bearer, HttpResponse* out, int timeout_ms) {
    bool tls; std::string host, path; int port;
    if (!split_url(url, &tls, &host, &port, &path)) return false;
    out->status = 0;
    out->body.clear();
    bool ok = false;
    HINTERNET s = WinHttpOpen(L"KI1Recomp", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return false;
    WinHttpSetTimeouts(s, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
    if (HINTERNET c = WinHttpConnect(s, widen(host).c_str(), (INTERNET_PORT)port, 0)) {
        if (HINTERNET r = WinHttpOpenRequest(c, widen(method).c_str(), widen(path).c_str(), nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, tls ? WINHTTP_FLAG_SECURE : 0)) {
            std::wstring hdr = L"Content-Type: application/json\r\n";
            if (!bearer.empty()) hdr += L"Authorization: Bearer " + widen(bearer) + L"\r\n";
            if (WinHttpSendRequest(r, hdr.c_str(), (DWORD)-1, body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(),
                                   (DWORD)body.size(), (DWORD)body.size(), 0) &&
                WinHttpReceiveResponse(r, nullptr)) {
                DWORD status = 0, len = sizeof status;
                WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
                out->status = (int)status;
                ok = true;
                for (;;) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(r, &avail)) { ok = false; break; }
                    if (avail == 0) break;
                    if (out->body.size() + avail > kMaxBody) { ok = false; break; }
                    std::string chunk(avail, '\0');
                    DWORD got = 0;
                    if (!WinHttpReadData(r, chunk.data(), avail, &got)) { ok = false; break; }
                    out->body.append(chunk.data(), got);
                }
            }
            WinHttpCloseHandle(r);
        }
        WinHttpCloseHandle(c);
    }
    WinHttpCloseHandle(s);
    return ok;
}
#else
// HTTP/1.1 sin TLS sobre un socket TCP (solo para probar con un servidor local).
bool http_request(const std::string& method, const std::string& url, const std::string& body,
                  const std::string& bearer, HttpResponse* out, int timeout_ms) {
    bool tls; std::string host, path; int port;
    if (!split_url(url, &tls, &host, &port, &path) || tls) return false;
    out->status = 0;
    out->body.clear();
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) return false;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    bool connected = s >= 0 && connect(s, res->ai_addr, res->ai_addrlen) == 0;
    freeaddrinfo(res);
    if (!connected) { if (s >= 0) close(s); return false; }
    std::string req = method + " " + path + " HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\nUser-Agent: KI1Recomp\r\n";
    if (!bearer.empty()) req += "Authorization: Bearer " + bearer + "\r\n";
    if (!body.empty() || method == "POST") req += "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
    req += "\r\n" + body;
    for (size_t sent = 0; sent < req.size();) {
        ssize_t n = send(s, req.data() + sent, req.size() - sent, 0);
        if (n <= 0) { close(s); return false; }
        sent += (size_t)n;
    }
    std::string all;
    char buf[4096];
    for (;;) {
        ssize_t n = recv(s, buf, sizeof buf, 0);
        if (n <= 0) break;
        all.append(buf, (size_t)n);
        if (all.size() > kMaxBody + 8192) { close(s); return false; }
    }
    close(s);
    size_t he = all.find("\r\n\r\n");
    if (all.rfind("HTTP/1.", 0) != 0 || he == std::string::npos) return false;
    out->status = atoi(all.c_str() + all.find(' ') + 1);
    std::string headers = all.substr(0, he);
    for (char& ch : headers) ch = (char)tolower((unsigned char)ch);
    std::string rest = all.substr(he + 4);
    if (headers.find("transfer-encoding: chunked") != std::string::npos) {
        size_t p = 0;
        while (p < rest.size()) {
            size_t eol = rest.find("\r\n", p);
            if (eol == std::string::npos) break;
            size_t n = strtoul(rest.c_str() + p, nullptr, 16);
            if (n == 0) break;
            out->body.append(rest, eol + 2, n);
            p = eol + 2 + n + 2;
        }
    } else out->body = rest;
    return true;
}
#endif
