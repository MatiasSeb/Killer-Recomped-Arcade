// index.js — servidor de salas de ki1 (Cloudflare Worker + un Durable Object por sala).
//
//   POST   /v1/rooms               crear sala            -> 201 { code, token, expires_in }
//   POST   /v1/rooms/:code/join    unirse                -> 200 { token, peer: { public, local } }
//   GET    /v1/rooms/:code/peer    ¿llegó el rival?      -> 200 { peer } | 202 { waiting: true }
//   DELETE /v1/rooms/:code         cerrar (ya conectados o cancelado) -> 204
//
// Las dos últimas llevan "Authorization: Bearer <token>". Errores: { error } con 400 bad_request,
// 403 forbidden, 404 not_found (no existe o caducó), 409 full | protocol | version | build,
// 413 too_large, 429 too_many. Ver docs/salas.md.
import {
  MAX_BODY, ROOM_TTL_MS, createRoom, expired, joinRoom, newCode, newToken, normalizeCode,
  parsePlayer, peerFor, roleOf,
} from "./logic.js";

const randomBytes = (n) => crypto.getRandomValues(new Uint8Array(n));

const json = (status, body) =>
  new Response(body === undefined ? null : JSON.stringify(body), {
    status,
    headers: body === undefined ? {} : { "content-type": "application/json; charset=utf-8", "cache-control": "no-store" },
  });

async function readJson(request) {
  const text = await request.text();
  if (text.length > MAX_BODY) return { error: json(413, { error: "too_large" }) };
  try {
    return { body: JSON.parse(text) };
  } catch {
    return { error: json(400, { error: "bad_request" }) };
  }
}

// Límite por IP con el binding de Rate Limiting de Workers (si no está configurado, no limita).
async function allowed(limiter, key) {
  if (!limiter) return true;
  try {
    const { success } = await limiter.limit({ key });
    return success;
  } catch {
    return true;          // si el limitador falla, mejor dejar jugar
  }
}

const bearer = (request) => {
  const h = request.headers.get("authorization") || "";
  return h.startsWith("Bearer ") ? h.slice(7).trim() : "";
};

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    const ip = request.headers.get("cf-connecting-ip") || "";
    const parts = url.pathname.split("/").filter(Boolean);       // ["v1", "rooms", code, action]

    if (url.pathname === "/" && request.method === "GET") return json(200, { service: "ki1-salas", ok: true });
    if (parts[0] !== "v1" || parts[1] !== "rooms" || parts.length > 4) return json(404, { error: "not_found" });

    // crear
    if (parts.length === 2) {
      if (request.method !== "POST") return json(405, { error: "method" });
      if (!(await allowed(env.CREATE_LIMIT, ip))) return json(429, { error: "too_many" });
      const r = await readJson(request);
      if (r.error) return r.error;
      const p = parsePlayer(r.body, ip);
      if (!p.ok) return json(400, { error: p.error });
      // Un código ya usado (muy raro: 31^6 ≈ 887 millones) se cambia por otro.
      for (let i = 0; i < 5; ++i) {
        const code = newCode(randomBytes);
        const res = await env.ROOMS.get(env.ROOMS.idFromName(code)).fetch("https://sala/create", {
          method: "POST",
          body: JSON.stringify({ code, player: p.player, token: newToken(randomBytes) }),
        });
        if (res.status !== 409) return res;
      }
      return json(503, { error: "busy" });
    }

    const code = normalizeCode(decodeURIComponent(parts[2]));
    if (!code) return json(404, { error: "not_found" });
    const stub = env.ROOMS.get(env.ROOMS.idFromName(code));

    if (parts[3] === "join" && request.method === "POST") {
      // probar códigos al azar sale caro: pocos intentos por minuto y por IP
      if (!(await allowed(env.JOIN_LIMIT, ip))) return json(429, { error: "too_many" });
      const r = await readJson(request);
      if (r.error) return r.error;
      const p = parsePlayer(r.body, ip);
      if (!p.ok) return json(400, { error: p.error });
      return stub.fetch("https://sala/join", { method: "POST", body: JSON.stringify({ player: p.player, token: newToken(randomBytes) }) });
    }
    if (parts[3] === "peer" && request.method === "GET")
      return stub.fetch("https://sala/peer", { headers: { authorization: `Bearer ${bearer(request)}` } });
    if (parts.length === 3 && request.method === "DELETE")
      return stub.fetch("https://sala/close", { method: "POST", headers: { authorization: `Bearer ${bearer(request)}` } });
    return json(404, { error: "not_found" });
  },
};

// Una instancia por código. Guarda la sala hasta que se cierra o caduca (alarma a los 10 minutos).
export class Room {
  constructor(state, env) {
    this.state = state;
    this.env = env;
  }

  now() {
    return Date.now();
  }

  async load() {
    const room = await this.state.storage.get("room");
    if (room && expired(room, this.now())) {
      await this.state.storage.deleteAll();
      return null;
    }
    return room || null;
  }

  async fetch(request) {
    const action = new URL(request.url).pathname.slice(1);
    const room = await this.load();
    const now = this.now();

    if (action === "create") {
      const { code, player, token } = await request.json();
      if (room) return json(409, { error: "taken" });
      await this.state.storage.put("room", createRoom(code, player, token, now));
      await this.state.storage.setAlarm(now + ROOM_TTL_MS);
      return json(201, { code, token, expires_in: Math.floor(ROOM_TTL_MS / 1000) });
    }
    if (action === "join") {
      if (!room) return json(404, { error: "not_found" });
      const { player, token } = await request.json();
      const r = joinRoom(room, player, token, now);
      if (!r.ok) return json(r.status, { error: r.error, host_version: r.host_version });
      await this.state.storage.put("room", room);
      return json(200, r.body);
    }
    if (action === "peer") {
      if (!room) return json(404, { error: "not_found" });
      const r = peerFor(room, bearer(request), now);
      return json(r.status, r.body);
    }
    if (action === "close") {
      if (!room) return json(204);
      if (!roleOf(room, bearer(request))) return json(403, { error: "forbidden" });
      await this.state.storage.deleteAll();
      return json(204);
    }
    return json(404, { error: "not_found" });
  }

  async alarm() {
    await this.state.storage.deleteAll();
  }
}
