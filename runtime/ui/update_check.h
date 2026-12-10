// update_check.h — ¿hay una versión nueva en GitHub Releases? (solo avisa; nunca descarga nada)
#pragma once
#include <memory>
#include <optional>
#include <string>

struct ReleaseInfo { std::string tag, url; };

// Compara versiones "v1.2.3" / "1.2" por números (sin "v"); <0, 0 o >0. Las partes que faltan valen 0.
int compare_versions(const std::string& a, const std::string& b);
// tag es una versión válida y mayor que current.
bool is_newer(const std::string& current, const std::string& tag);
// Lee la respuesta de /repos/<o>/<r>/releases/latest. false si es borrador, prerelease, si falta algo
// o si el enlace no es de https://github.com/.
bool parse_latest_release(const std::string& json, ReleaseInfo* out);

// Consulta en segundo plano (WinHTTP, User-Agent genérico, sin datos personales). Si no hay red o
// GitHub no responde, simplemente no hay aviso. El hilo no retiene la salida del programa.
class UpdateCheck {
public:
    void start(const std::string& repo);                    // "dueño/nombre"
    void fake(const std::string& tag, const std::string& url); // pruebas (KI_UPDATE_FAKE)
    std::optional<ReleaseInfo> newer(const std::string& current) const;
private:
    struct State;
    std::shared_ptr<State> st_;
};
