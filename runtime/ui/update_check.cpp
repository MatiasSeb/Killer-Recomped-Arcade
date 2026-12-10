#include "ui/update_check.h"
#include <nlohmann/json.hpp>
#include <cctype>
#include <mutex>
#include <thread>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#endif

static bool parse_version(const std::string& s, std::vector<long>* out) {
    size_t i = (!s.empty() && (s[0] == 'v' || s[0] == 'V')) ? 1 : 0;
    if (i >= s.size()) return false;
    out->clear();
    while (i < s.size()) {
        if (!isdigit((unsigned char)s[i])) return false;
        long n = 0;
        while (i < s.size() && isdigit((unsigned char)s[i])) n = n * 10 + (s[i++] - '0');
        out->push_back(n);
        if (i < s.size()) { if (s[i] != '.') return false; ++i; if (i == s.size()) return false; }
    }
    return true;
}

int compare_versions(const std::string& a, const std::string& b) {
    std::vector<long> x, y;
    parse_version(a, &x);
    parse_version(b, &y);
    for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
        long p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
        if (p != q) return p < q ? -1 : 1;
    }
    return 0;
}

bool is_newer(const std::string& current, const std::string& tag) {
    std::vector<long> v;
    return parse_version(tag, &v) && compare_versions(tag, current) > 0;
}

bool parse_latest_release(const std::string& json, ReleaseInfo* out) {
    auto j = nlohmann::json::parse(json, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return false;
    if (j.value("draft", false) || j.value("prerelease", false)) return false;
    if (!j.contains("tag_name") || !j["tag_name"].is_string() || !j.contains("html_url") || !j["html_url"].is_string()) return false;
    std::string url = j["html_url"];
    if (url.rfind("https://github.com/", 0) != 0) return false;
    out->tag = j["tag_name"];
    out->url = url;
    return true;
}

struct UpdateCheck::State {
    std::mutex mu;
    std::optional<ReleaseInfo> latest;
};

#ifdef _WIN32
static bool https_get(const std::wstring& host, const std::wstring& path, std::string* body) {
    bool ok = false;
    HINTERNET s = WinHttpOpen(L"KI1Recomp", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return false;
    WinHttpSetTimeouts(s, 5000, 5000, 5000, 5000);
    if (HINTERNET c = WinHttpConnect(s, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0)) {
        if (HINTERNET r = WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)) {
            WinHttpAddRequestHeaders(r, L"Accept: application/vnd.github+json", (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
            if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
                DWORD status = 0, len = sizeof status;
                WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
                if (status == 200) {
                    ok = true;
                    for (;;) {
                        DWORD avail = 0;
                        if (!WinHttpQueryDataAvailable(r, &avail)) { ok = false; break; }
                        if (avail == 0) break;
                        if (body->size() + avail > (1u << 20)) { ok = false; break; }   // nunca más de 1 MB
                        std::string chunk(avail, '\0');
                        DWORD got = 0;
                        if (!WinHttpReadData(r, chunk.data(), avail, &got)) { ok = false; break; }
                        body->append(chunk.data(), got);
                    }
                }
            }
            WinHttpCloseHandle(r);
        }
        WinHttpCloseHandle(c);
    }
    WinHttpCloseHandle(s);
    return ok;
}
#endif

void UpdateCheck::start(const std::string& repo) {
    st_ = std::make_shared<State>();
#ifdef _WIN32
    std::shared_ptr<State> st = st_;
    std::wstring path = L"/repos/" + std::wstring(repo.begin(), repo.end()) + L"/releases/latest";
    std::thread([st, path]() {
        std::string body;
        ReleaseInfo r;
        if (https_get(L"api.github.com", path, &body) && parse_latest_release(body, &r)) {
            std::lock_guard<std::mutex> l(st->mu);
            st->latest = r;
        }
    }).detach();
#else
    (void)repo;
#endif
}

void UpdateCheck::fake(const std::string& tag, const std::string& url) {
    st_ = std::make_shared<State>();
    st_->latest = ReleaseInfo{tag, url};
}

std::optional<ReleaseInfo> UpdateCheck::newer(const std::string& current) const {
    if (!st_) return std::nullopt;
    std::lock_guard<std::mutex> l(st_->mu);
    if (st_->latest && is_newer(current, st_->latest->tag)) return st_->latest;
    return std::nullopt;
}
