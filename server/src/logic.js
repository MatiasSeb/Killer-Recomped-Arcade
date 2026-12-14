// logic.js — reglas del servidor de salas, sin nada de Cloudflare (se prueban con node --test).
//
// Una sala junta a dos jugadores: el anfitrión la crea con su dirección (IP:puerto UDP pública y
// local) y recibe un código de 6 caracteres; el invitado se une con ese código y recibe la
// dirección del anfitrión; el anfitrión, al preguntar, recibe la del invitado. Después cada exe
// se conecta directo por UDP (hole punching). El servidor no ve ni guarda nada de la partida.

// Sin 0/O ni 1/I/L para que el código se pueda dictar sin confusiones.
export const CODE_ALPHABET = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
export const CODE_LENGTH = 6;
export const ROOM_TTL_MS = 10 * 60 * 1000;          // la sala caduca a los 10 minutos
export const MAX_BODY = 2048;                       // bytes: los cuerpos válidos miden ~200

// Código nuevo con números aleatorios de `randomBytes(n)` (crypto.getRandomValues en el Worker).
// Se descarta el sesgo del módulo: solo se usan bytes < 248 (8 * 31).
export function newCode(randomBytes) {
  let out = "";
  while (out.length < CODE_LENGTH) {
    for (const b of randomBytes(CODE_LENGTH * 2)) {
      if (b >= 248) continue;
      out += CODE_ALPHABET[b % CODE_ALPHABET.length];
      if (out.length === CODE_LENGTH) break;
    }
  }
  return out;
}

// "k7q-m2x", " K7Q M2X " -> "K7QM2X". null si no es un código posible.
export function normalizeCode(s) {
  if (typeof s !== "string") return null;
  const c = s.toUpperCase().replace(/[\s-]/g, "");
  if (c.length !== CODE_LENGTH) return null;
  for (const ch of c) if (!CODE_ALPHABET.includes(ch)) return null;
  return c;
}

export function newToken(randomBytes) {
  return Array.from(randomBytes(16), (b) => b.toString(16).padStart(2, "0")).join("");
}

// "1.2.3.4:5678" -> { ip, port } (solo IPv4: el juego usa UDP sobre IPv4). null si no vale.
export function parseEndpoint(s) {
  if (typeof s !== "string" || s.length > 21) return null;
  const m = /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3}):(\d{1,5})$/.exec(s);
  if (!m) return null;
  const parts = m.slice(1, 5).map(Number);
  const port = Number(m[5]);
  if (parts.some((p) => p > 255) || port < 1 || port > 65535) return null;
  return { ip: parts.join("."), port };
}

export function isIPv4(s) {
  return typeof s === "string" && parseEndpoint(s + ":1") !== null;
}

// Cuerpo de crear/unirse: { proto, version, build, public?, local }.
//   proto   versión del protocolo online del exe (entero)
//   version versión del exe ("0.3.0")
//   build   huella de la partida (16 hex: contenido + versión + commit)
//   public  IP:puerto que vio el STUN (si el STUN falló se usa la IP de la petición + el puerto local)
//   local   IP:puerto en su red de casa (por si los dos juegan en la misma casa)
// Devuelve { ok: true, player } o { ok: false, error }.
export function parsePlayer(body, requestIp) {
  if (!body || typeof body !== "object") return { ok: false, error: "bad_request" };
  const { proto, version, build } = body;
  if (!Number.isInteger(proto) || proto < 0 || proto > 1000) return { ok: false, error: "bad_request" };
  if (typeof version !== "string" || !/^[0-9A-Za-z.+-]{1,32}$/.test(version)) return { ok: false, error: "bad_request" };
  if (typeof build !== "string" || !/^[0-9a-f]{16}$/.test(build)) return { ok: false, error: "bad_request" };
  const local = parseEndpoint(body.local);
  if (!local) return { ok: false, error: "bad_request" };
  let pub = body.public === undefined || body.public === "" ? null : parseEndpoint(body.public);
  if (body.public !== undefined && body.public !== "" && !pub) return { ok: false, error: "bad_request" };
  if (!pub) {
    if (!isIPv4(requestIp)) return { ok: false, error: "no_public_address" };
    pub = { ip: requestIp, port: local.port };
  }
  return {
    ok: true,
    player: { proto, version, build, public: `${pub.ip}:${pub.port}`, local: `${local.ip}:${local.port}` },
  };
}

// ---------------------------------------------------------------- estado de una sala
// room = { code, created, host: {...player, token}, guest: null | {...player, token} }

export function createRoom(code, player, token, now) {
  return { code, created: now, host: { ...player, token }, guest: null };
}

export function expired(room, now) {
  return !room || now - room.created >= ROOM_TTL_MS;
}

const endpoints = (p) => ({ public: p.public, local: p.local });

// Unirse: comprueba que los dos exe pueden jugar juntos y dice por qué no si no pueden.
//   protocol  distinto protocolo online (uno tiene que actualizar)
//   version   distinta versión del exe (mismo protocolo)
//   build     misma versión pero distinta huella: otra revisión del juego o del disco
export function joinRoom(room, player, token, now) {
  if (expired(room, now)) return { ok: false, status: 404, error: "not_found" };
  if (room.guest) return { ok: false, status: 409, error: "full" };
  const h = room.host;
  if (player.proto !== h.proto) return { ok: false, status: 409, error: "protocol", host_version: h.version };
  if (player.version !== h.version) return { ok: false, status: 409, error: "version", host_version: h.version };
  if (player.build !== h.build) return { ok: false, status: 409, error: "build", host_version: h.version };
  room.guest = { ...player, token };
  return { ok: true, status: 200, body: { token, peer: endpoints(h) } };
}

// Quién pregunta según su token: "host", "guest" o null.
export function roleOf(room, token) {
  if (!room || typeof token !== "string" || token.length !== 32) return null;
  if (room.host.token === token) return "host";
  if (room.guest && room.guest.token === token) return "guest";
  return null;
}

// El anfitrión pregunta por el invitado: 202 mientras nadie se une.
export function peerFor(room, token, now) {
  if (expired(room, now)) return { status: 404, body: { error: "not_found" } };
  const role = roleOf(room, token);
  if (!role) return { status: 403, body: { error: "forbidden" } };
  const other = role === "host" ? room.guest : room.host;
  if (!other) return { status: 202, body: { waiting: true } };
  return { status: 200, body: { peer: endpoints(other) } };
}
