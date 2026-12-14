# Servidor de salas (online con código)

Hito 3 del launcher ([diseño](superpowers/specs/2026-12-09-launcher-design.md), §6). El servidor solo junta
a dos jugadores: no ve ni guarda nada de la partida. Vive en `server/` y corre en Cloudflare Workers
(plan gratuito): un Worker y un Durable Object por sala.

## Flujo

1. A pulsa **Crear sala**. Su exe pregunta a un servidor STUN público su dirección UDP pública y manda
   `POST /v1/rooms` con `{proto, version, build, public, local}`. Recibe un código (`K7Q-M2X`).
2. A le pasa el código a B. B pulsa **Unirse**, lo escribe y su exe manda `POST /v1/rooms/K7QM2X/join`
   con sus datos. El servidor compara protocolo, versión del exe y huella: si no coinciden responde
   por qué. Si coinciden, B recibe la dirección de A.
3. A pregunta cada medio segundo `GET /v1/rooms/K7QM2X/peer` hasta recibir la dirección de B, y cierra
   la sala (`DELETE`).
4. Los dos se mandan paquetes UDP a la vez a la dirección pública y a la local del otro (hole
   punching) hasta que llega uno. Desde ahí sigue el saludo de siempre (`netplay.cpp`).

## API

Todo en JSON. `Authorization: Bearer <token>` en `peer` y `DELETE`.

| Método | Ruta | Cuerpo | Respuesta |
|---|---|---|---|
| POST | `/v1/rooms` | jugador | `201 {code, token, expires_in}` |
| POST | `/v1/rooms/:code/join` | jugador | `200 {token, peer: {public, local}}` |
| GET | `/v1/rooms/:code/peer` | | `200 {peer}` o `202 {waiting: true}` |
| DELETE | `/v1/rooms/:code` | | `204` |

Jugador: `{proto: 3, version: "0.3.0", build: "0123456789abcdef", public: "1.2.3.4:40000", local: "192.168.1.10:7845"}`.
`public` es opcional: si el STUN falló, el servidor usa la IP de la petición y el puerto de `local`.

Errores (`{error}`): `400 bad_request`, `403 forbidden`, `404 not_found` (no existe o caducó),
`409 full`, `409 protocol` / `409 version` / `409 build` (con `host_version`), `413 too_large`,
`429 too_many`.

- Códigos de 6 caracteres de `23456789ABCDEFGHJKMNPQRSTUVWXYZ` (sin 0/O ni 1/I/L). Se aceptan en
  minúsculas y con guion o espacios.
- La sala caduca a los 10 minutos (una alarma del Durable Object la borra).
- Por IP: 10 salas nuevas y 30 intentos de unirse por minuto (binding de Rate Limiting).
- Sin registros (`observability.enabled = false`).

## Probar

```powershell
cd server
npm test               # node --test, sin dependencias
npx wrangler dev       # servidor local en http://localhost:8787
```

El exe acepta otro servidor con `--room-server http://localhost:8787` o `[net] room_server` en `game.ini`.

## Desplegar (lo hace el dueño de la cuenta de Cloudflare)

```powershell
cd server
npx wrangler login     # abre el navegador para autorizar
npx wrangler deploy    # crea ki1-salas.<tu-subdominio>.workers.dev
```

La primera vez Cloudflare pide elegir el subdominio `workers.dev` de la cuenta. Después, la URL que
imprime `wrangler deploy` va en `KI1_ROOM_SERVER` de `CMakeLists.txt` para que el exe de Releases la
traiga por defecto.
