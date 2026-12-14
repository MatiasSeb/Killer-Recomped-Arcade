// http.h — peticiones HTTP(S) cortas con JSON para el servidor de salas.
// Windows: WinHTTP (https y http, respeta el proxy del sistema). Resto: solo http (pruebas locales
// contra `wrangler dev`).
#pragma once
#include <string>

struct HttpResponse { int status = 0; std::string body; };

// "https://host[:puerto]/ruta" -> partes. false si no es http(s) o no tiene host.
bool split_url(const std::string& url, bool* tls, std::string* host, int* port, std::string* path);

// method "GET" | "POST" | "DELETE"; body JSON (vacío = sin cuerpo); bearer vacío = sin
// Authorization. true si hubo respuesta (cualquier código); false sin red, DNS, TLS o tiempo
// agotado. Nunca lee más de 64 KB.
bool http_request(const std::string& method, const std::string& url, const std::string& body,
                  const std::string& bearer, HttpResponse* out, int timeout_ms = 5000);
