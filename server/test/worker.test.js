// El Worker y el Durable Object de punta a punta, con un almacenamiento y un namespace en memoria
// (lo mismo que hace Cloudflare, sin red).
import { test } from "node:test";
import assert from "node:assert/strict";
import worker, { Room } from "../src/index.js";
import { ROOM_TTL_MS } from "../src/logic.js";

class FakeStorage {
  constructor() { this.m = new Map(); this.alarm = null; }
  async get(k) { return structuredClone(this.m.get(k)); }
  async put(k, v) { this.m.set(k, structuredClone(v)); }
  async deleteAll() { this.m.clear(); }
  async setAlarm(t) { this.alarm = t; }
}

function makeEnv({ limit = Infinity } = {}) {
  const rooms = new Map();
  let clock = 1_000_000;
  const counts = new Map();
  const limiter = { async limit({ key }) { const n = (counts.get(key) || 0) + 1; counts.set(key, n); return { success: n <= limit }; } };
  const env = {
    CREATE_LIMIT: limiter,
    JOIN_LIMIT: limiter,
    ROOMS: {
      idFromName: (name) => name,
      get(id) {
        if (!rooms.has(id)) {
          const r = new Room({ storage: new FakeStorage() }, env);
          r.now = () => clock;
          rooms.set(id, r);
        }
        return { fetch: (url, init) => rooms.get(id).fetch(new Request(url, init)) };
      },
    },
  };
  return { env, rooms, advance: (ms) => { clock += ms; } };
}

const call = (env, method, path, { body, token, ip = "200.9.9.9" } = {}) =>
  worker.fetch(new Request("https://salas.example" + path, {
    method,
    body: body === undefined ? undefined : typeof body === "string" ? body : JSON.stringify(body),
    headers: { "cf-connecting-ip": ip, ...(token ? { authorization: `Bearer ${token}` } : {}) },
  }), env);

const me = (over = {}) => ({ proto: 3, version: "0.3.0", build: "0123456789abcdef", public: "200.1.2.3:40000", local: "192.168.1.10:7845", ...over });

test("crear, unirse, ver al rival y cerrar", async () => {
  const { env } = makeEnv();
  const c = await call(env, "POST", "/v1/rooms", { body: me() });
  assert.equal(c.status, 201);
  const { code, token: host, expires_in } = await c.json();
  assert.match(code, /^[2-9A-HJKMNP-Z]{6}$/);
  assert.equal(expires_in, 600);

  const w = await call(env, "GET", `/v1/rooms/${code}/peer`, { token: host });
  assert.equal(w.status, 202);

  // el invitado escribe el código en minúsculas y con guion
  const pretty = `${code.slice(0, 3).toLowerCase()}-${code.slice(3).toLowerCase()}`;
  const j = await call(env, "POST", `/v1/rooms/${pretty}/join`, { body: me({ public: "190.5.5.5:50000", local: "10.0.0.2:50000" }), ip: "190.5.5.5" });
  assert.equal(j.status, 200);
  const jb = await j.json();
  assert.deepEqual(jb.peer, { public: "200.1.2.3:40000", local: "192.168.1.10:7845" });

  const p = await call(env, "GET", `/v1/rooms/${code}/peer`, { token: host });
  assert.equal(p.status, 200);
  assert.deepEqual((await p.json()).peer, { public: "190.5.5.5:50000", local: "10.0.0.2:50000" });

  assert.equal((await call(env, "DELETE", `/v1/rooms/${code}`, { token: "f".repeat(32) })).status, 403);
  assert.equal((await call(env, "DELETE", `/v1/rooms/${code}`, { token: host })).status, 204);
  assert.equal((await call(env, "GET", `/v1/rooms/${code}/peer`, { token: host })).status, 404);
});

test("errores con su motivo", async () => {
  const { env } = makeEnv();
  const { code } = await (await call(env, "POST", "/v1/rooms", { body: me() })).json();
  const err = async (res) => [res.status, (await res.json()).error];
  assert.deepEqual(await err(await call(env, "POST", `/v1/rooms/${code}/join`, { body: me({ version: "0.2.0" }) })), [409, "version"]);
  assert.deepEqual(await err(await call(env, "POST", `/v1/rooms/${code}/join`, { body: me({ proto: 2 }) })), [409, "protocol"]);
  assert.deepEqual(await err(await call(env, "POST", `/v1/rooms/${code}/join`, { body: me({ build: "ffffffffffffffff" }) })), [409, "build"]);
  assert.deepEqual(await err(await call(env, "POST", "/v1/rooms/ZZZZZZ/join", { body: me() })), [404, "not_found"]);
  assert.deepEqual(await err(await call(env, "POST", "/v1/rooms/no-vale/join", { body: me() })), [404, "not_found"]);
  assert.deepEqual(await err(await call(env, "POST", "/v1/rooms", { body: "{no es json" })), [400, "bad_request"]);
  assert.deepEqual(await err(await call(env, "POST", "/v1/rooms", { body: "x".repeat(5000) })), [413, "too_large"]);
  assert.deepEqual(await err(await call(env, "GET", `/v1/rooms/${code}/peer`)), [403, "forbidden"]);
  assert.equal((await call(env, "POST", `/v1/rooms/${code}/join`, { body: me() })).status, 200);
  assert.deepEqual(await err(await call(env, "POST", `/v1/rooms/${code}/join`, { body: me() })), [409, "full"]);
});

test("la sala caduca y la alarma la borra", async () => {
  const { env, rooms, advance } = makeEnv();
  const { code } = await (await call(env, "POST", "/v1/rooms", { body: me() })).json();
  const room = rooms.get(code);
  assert.equal(room.state.storage.alarm, 1_000_000 + ROOM_TTL_MS);
  advance(ROOM_TTL_MS);
  assert.equal((await call(env, "POST", `/v1/rooms/${code}/join`, { body: me() })).status, 404);
  await room.alarm();
  assert.equal(room.state.storage.m.size, 0);
});

test("límite de salas por IP", async () => {
  const { env } = makeEnv({ limit: 2 });
  assert.equal((await call(env, "POST", "/v1/rooms", { body: me() })).status, 201);
  assert.equal((await call(env, "POST", "/v1/rooms", { body: me() })).status, 201);
  assert.equal((await call(env, "POST", "/v1/rooms", { body: me() })).status, 429);
  assert.equal((await call(env, "POST", "/v1/rooms", { body: me(), ip: "190.5.5.5" })).status, 201);
});

test("sin STUN la dirección pública sale de la petición", async () => {
  const { env } = makeEnv();
  const { code } = await (await call(env, "POST", "/v1/rooms", { body: me({ public: undefined }), ip: "201.2.2.2" })).json();
  const jb = await (await call(env, "POST", `/v1/rooms/${code}/join`, { body: me() })).json();
  assert.equal(jb.peer.public, "201.2.2.2:7845");
});

test("rutas desconocidas", async () => {
  const { env } = makeEnv();
  assert.equal((await call(env, "GET", "/")).status, 200);
  assert.equal((await call(env, "GET", "/otra")).status, 404);
  assert.equal((await call(env, "GET", "/v1/rooms")).status, 405);
});
