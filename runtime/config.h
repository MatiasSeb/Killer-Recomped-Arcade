// config.h — lector mínimo de .ini ([seccion] clave = valor, comentarios con ; o #).
#pragma once
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include <filesystem>
#include "content/fsutil.h"

class Ini {
public:
    bool load(const std::string& path) {
        FILE* f = fopen_u(path_from_utf8(path), "rb");
        if (!f) return false;
        std::string text;
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
        fclose(f);
        return load_text(text, path);
    }
    // Lee el contenido de un .ini ya en memoria (p. ej. la plantilla incluida en el exe).
    bool load_text(const std::string& text, const std::string& path) {
        std::string sec;
        size_t pos = 0;
        while (pos < text.size()) {
            size_t e = text.find('\n', pos);
            std::string l = trim(text.substr(pos, e == std::string::npos ? std::string::npos : e - pos));
            pos = e == std::string::npos ? text.size() : e + 1;
            if (l.empty() || l[0] == ';' || l[0] == '#') continue;
            if (l[0] == '[') { size_t e = l.find(']'); sec = lower(trim(l.substr(1, e == std::string::npos ? std::string::npos : e - 1))); continue; }
            size_t eq = l.find('=');
            if (eq == std::string::npos) continue;
            std::string k = lower(trim(l.substr(0, eq))), v = trim(l.substr(eq + 1));
            // comentario al final de la línea: " ; ..." o " # ..."
            for (size_t p = 1; p < v.size(); ++p)
                if ((v[p] == ';' || v[p] == '#') && (v[p - 1] == ' ' || v[p - 1] == '\t')) { v = trim(v.substr(0, p)); break; }
            if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
            kv_[sec + "." + k] = v;
        }
        path_ = path;
        return true;
    }
    std::string str(const std::string& key, const std::string& def = "") const {
        auto it = kv_.find(lower(key));
        return it == kv_.end() ? def : it->second;
    }
    int num(const std::string& key, int def) const {
        auto it = kv_.find(lower(key));
        return it == kv_.end() || it->second.empty() ? def : (int)strtol(it->second.c_str(), nullptr, 0);
    }
    bool flag(const std::string& key, bool def) const {
        auto it = kv_.find(lower(key));
        if (it == kv_.end()) return def;
        std::string v = lower(it->second);
        return v == "1" || v == "true" || v == "yes" || v == "on" || v == "si" || v == "sí";
    }
    const std::string& path() const { return path_; }
    void set(const std::string& key, const std::string& v) { kv_[lower(key)] = v; }

    // Escribe valores ("seccion.clave" -> valor) en el archivo conservando comentarios, orden y
    // formato: cambia sólo el valor de las líneas que existen y agrega las que faltan al final de
    // su sección (o una sección nueva al final del archivo).
    static bool update_file(const std::string& path, const std::vector<std::pair<std::string, std::string>>& kv) {
        bool crlf = false;                     // conservar el fin de línea del archivo
        std::vector<std::string> lines;
        if (FILE* f = fopen_u(path_from_utf8(path), "rb")) {
            char buf[1024];
            while (fgets(buf, sizeof buf, f)) {
                std::string l = buf;
                if (l.size() >= 2 && l[l.size() - 2] == 13) crlf = true;     // CR LF
                while (!l.empty() && (l.back() == 10 || l.back() == 13)) l.pop_back();
                lines.push_back(l);
            }
            fclose(f);
        }
        std::vector<bool> done(kv.size(), false);
        auto split = [](const std::string& k, std::string& sec, std::string& key) {
            size_t d = k.rfind('.');
            sec = lower(k.substr(0, d));
            key = lower(k.substr(d + 1));
        };
        std::map<std::string, size_t> sec_end;     // sección -> índice tras su última línea con contenido
        std::string sec;
        for (size_t i = 0; i < lines.size(); ++i) {
            std::string t = trim(lines[i]);
            if (t.empty() || t[0] == ';' || t[0] == '#') continue;
            if (t[0] == '[') {
                size_t e = t.find(']');
                sec = lower(trim(t.substr(1, e == std::string::npos ? std::string::npos : e - 1)));
                sec_end[sec] = i + 1;
                continue;
            }
            sec_end[sec] = i + 1;
            size_t eq = lines[i].find('=');
            if (eq == std::string::npos) continue;
            std::string k = lower(trim(lines[i].substr(0, eq)));
            for (size_t j = 0; j < kv.size(); ++j) {
                std::string s2, k2;
                split(kv[j].first, s2, k2);
                if (done[j] || s2 != sec || k2 != k) continue;
                // conservar el espaciado y el comentario de la línea
                std::string rest = lines[i].substr(eq + 1);
                size_t vs = rest.find_first_not_of(" \t");
                std::string lead = vs == std::string::npos ? " " : rest.substr(0, vs);
                std::string comment;
                size_t old_len = 0;
                if (vs != std::string::npos) {
                    size_t c = std::string::npos;
                    for (size_t p = vs + 1; p < rest.size(); ++p)
                        if ((rest[p] == ';' || rest[p] == '#') && (rest[p - 1] == ' ' || rest[p - 1] == '\t')) { c = p; break; }
                    if (c != std::string::npos) { comment = rest.substr(c); old_len = c - vs; }
                }
                std::string val = kv[j].second;
                if (!comment.empty()) {
                    size_t pad = old_len > val.size() + 1 ? old_len - val.size() : 1;
                    val += std::string(pad, ' ') + comment;
                }
                lines[i] = lines[i].substr(0, eq + 1) + lead + val;
                done[j] = true;
            }
        }
        // claves nuevas: al final de su sección (de abajo hacia arriba para no mover índices)
        std::vector<std::pair<size_t, std::string>> inserts;
        std::map<std::string, std::vector<std::string>> new_secs;
        std::vector<std::string> new_order;
        for (size_t j = 0; j < kv.size(); ++j) {
            if (done[j]) continue;
            std::string s2, k2;
            split(kv[j].first, s2, k2);
            std::string l = k2 + " = " + kv[j].second;
            auto it = sec_end.find(s2);
            if (it != sec_end.end()) inserts.push_back({it->second, l});
            else { if (!new_secs.count(s2)) new_order.push_back(s2); new_secs[s2].push_back(l); }
        }
        // de abajo hacia arriba; en el mismo sitio, la última primero (así quedan en orden)
        std::stable_sort(inserts.begin(), inserts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (size_t n = inserts.size(); n-- > 0;) lines.insert(lines.begin() + (long)inserts[n].first, inserts[n].second);
        for (auto& s2 : new_order) {
            lines.push_back("");
            lines.push_back("[" + s2 + "]");
            for (auto& l : new_secs[s2]) lines.push_back(l);
        }
        std::string tmp = path + ".tmp";
        FILE* o = fopen_u(path_from_utf8(tmp), "wb");
        if (!o) return false;
        for (auto& l : lines) fprintf(o, crlf ? "%s\r\n" : "%s\n", l.c_str());
        std::error_code ec;
        if (fclose(o) != 0) { std::filesystem::remove(path_from_utf8(tmp), ec); return false; }
        std::filesystem::rename(path_from_utf8(tmp), path_from_utf8(path), ec);   // reemplaza el destino
        if (ec) { std::error_code e2; std::filesystem::remove(path_from_utf8(tmp), e2); }
        return !ec;
    }

    static std::string trim(const std::string& s) {
        size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
        return a == std::string::npos ? "" : s.substr(a, b - a + 1);
    }
    static std::string lower(std::string s) { for (auto& ch : s) ch = (char)tolower((unsigned char)ch); return s; }

private:
    std::map<std::string, std::string> kv_;
    std::string path_;
};
