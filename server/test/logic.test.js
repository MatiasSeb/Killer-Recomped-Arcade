import { test } from "node:test";
import assert from "node:assert/strict";
import {
  CODE_ALPHABET, CODE_LENGTH, ROOM_TTL_MS, createRoom, joinRoom, newCode, normalizeCode, parseEndpoint,
  parsePlayer, peerFor, roleOf,
} from "../src/logic.js";

const bytes = (...v) => (n) => Uint8Array.from({ length: n }, (_, i) => v[i % v.length]);

const player = (over = {}) => ({
  proto: 3, version: "0.3.0", build: "0123456789abcdef", public: "200.1.2.3:40000", local: "192.168.1.10:7845", ...over,
});

test("el código tiene 6 caracteres del alfabeto sin confusiones", () => {
  for (const ch of "01OIL") assert.ok(!CODE_ALPHABET.includes(ch));
  const c = newCode((n) => crypto.getRandomValues(new Uint8Array(n)));
  assert.equal(c.length, CODE_LENGTH);
  for (const ch of c) assert.ok(CODE_ALPHABET.includes(ch));
});

test("newCode descarta los bytes que darían sesgo", () => {
  // 250 y 255 se descartan; 0 -> '2', 31 -> '2' (31 % 31 = 0), 1 -> '3'
  assert.equal(newCode(bytes(250, 0, 255, 31, 1)), "223223");
});

test("normalizeCode acepta minúsculas, guion y espacios", () => {
  assert.equal(normalizeCode("k7q-m2x"), "K7QM2X");
  assert.equal(normalizeCode(" K7Q M2X "), "K7QM2X");
  assert.equal(normalizeCode("K7QM2"), null);          // corto
  assert.equal(normalizeCode("K7QM2O"), null);         // O no existe en el alfabeto
  assert.equal(normalizeCode(42), null);
});

test("parseEndpoint solo acepta IPv4:puerto", () => {
  assert.deepEqual(parseEndpoint("1.2.3.4:5678"), { ip: "1.2.3.4", port: 5678 });
  for (const bad of ["1.2.3.256:1", "1.2.3.4:0", "1.2.3.4:70000", "::1:80", "host:80", "1.2.3.4", ""])
    assert.equal(parseEndpoint(bad), null, bad);
});

test("parsePlayer valida el cuerpo y completa la dirección pública con la IP de la petición", () => {
  const ok = parsePlayer({ proto: 3, version: "0.3.0", build: "0123456789abcdef", local: "192.168.1.10:7845" }, "200.9.9.9");
  assert.ok(ok.ok);
  assert.equal(ok.player.public, "200.9.9.9:7845");
  assert.equal(parsePlayer({ ...player(), public: "nada" }, "200.9.9.9").error, "bad_request");
  assert.equal(parsePlayer({ ...player(), build: "XYZ" }, "").error, "bad_request");
  assert.equal(parsePlayer({ ...player(), proto: "3" }, "").error, "bad_request");
  assert.equal(parsePlayer({ ...player(), public: undefined }, "2001:db8::1").error, "no_public_address");
  assert.equal(parsePlayer(null, "").error, "bad_request");
});

test("unirse: devuelve el anfitrión y el anfitrión ve al invitado", () => {
  const room = createRoom("K7QM2X", player(), "a".repeat(32), 0);
  assert.equal(peerFor(room, "a".repeat(32), 1000).status, 202);
  const j = joinRoom(room, player({ public: "190.5.5.5:50000", local: "10.0.0.2:50000" }), "b".repeat(32), 1000);
  assert.ok(j.ok);
  assert.deepEqual(j.body.peer, { public: "200.1.2.3:40000", local: "192.168.1.10:7845" });
  assert.deepEqual(peerFor(room, "a".repeat(32), 2000).body.peer, { public: "190.5.5.5:50000", local: "10.0.0.2:50000" });
  assert.equal(roleOf(room, "b".repeat(32)), "guest");
  assert.equal(peerFor(room, "c".repeat(32), 2000).status, 403);
});

test("unirse: dice por qué no se puede jugar juntos", () => {
  const mk = () => createRoom("K7QM2X", player(), "a".repeat(32), 0);
  assert.equal(joinRoom(mk(), player({ proto: 2 }), "b".repeat(32), 1).error, "protocol");
  assert.equal(joinRoom(mk(), player({ version: "0.2.0" }), "b".repeat(32), 1).error, "version");
  const r = joinRoom(mk(), player({ build: "fedcba9876543210" }), "b".repeat(32), 1);
  assert.equal(r.error, "build");
  assert.equal(r.host_version, "0.3.0");
  const full = mk();
  joinRoom(full, player(), "b".repeat(32), 1);
  assert.equal(joinRoom(full, player(), "c".repeat(32), 2).error, "full");
});

test("la sala caduca a los 10 minutos", () => {
  const room = createRoom("K7QM2X", player(), "a".repeat(32), 0);
  assert.equal(joinRoom(room, player(), "b".repeat(32), ROOM_TTL_MS).error, "not_found");
  assert.equal(peerFor(room, "a".repeat(32), ROOM_TTL_MS).status, 404);
});
