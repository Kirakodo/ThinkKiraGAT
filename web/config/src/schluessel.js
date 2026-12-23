// ThinkKira – Schlüssel und Mesh-Nummer. Die Firmware bildet die Mesh-Nummer aus dem öffentlichen Schlüssel:
// Haben zwei Geräte denselben Schlüssel, gelten sie im Mesh als ein Gerät. Deshalb kommt der Schlüssel aus einer
// Sicherung nur auf genau das Gerät zurück, von dem sie stammt (Chip-Nummer). Gleich in M5, SX und GAT.
// SPDX-License-Identifier: GPL-3.0-only
import { create, toBinary } from "@bufbuild/protobuf";
import { Protobuf as P } from "@meshtastic/core";

// Sicherheits-Einstellungen ohne Bündelung schicken. device.setConfig() würde von selbst „begin“ senden, das „commit“
// danach ginge aber an die alte Mesh-Nummer und käme nicht mehr an: Das Gerät würde nicht speichern.
export function sicherheitSenden(d, security) {
  const a = create(P.Admin.AdminMessageSchema, {
    payloadVariant: { case: "setConfig", value: create(P.Config.ConfigSchema, { payloadVariant: { case: "security", value: security } }) },
  });
  return d.sendPacket(toBinary(P.Admin.AdminMessageSchema, a), P.Portnums.PortNum.ADMIN_APP, "self");
}

// MyNodeInfo.device_id (Feld 12) als Hex. Ältere Meshtastic-Bibliothek kennt das Feld nicht: dann unter $unknown.
export function chipNummer(i) {
  let b = i?.deviceId;
  if (!b?.length) {
    const u = i?.$unknown?.find((x) => x.no === 12)?.data;
    b = u?.length === 17 && u[0] === 16 ? u.subarray(1) : u?.length === 16 ? u : null;
  }
  if (!b?.length || b.every((x) => x === b[0])) return ""; // leer oder nicht gebrannt
  return [...b].map((x) => x.toString(16).padStart(2, "0")).join("");
}

// Neuer privater Schlüssel (X25519). Den öffentlichen und die neue Mesh-Nummer rechnet das Gerät selbst aus.
export function neuerSchluessel() {
  const k = crypto.getRandomValues(new Uint8Array(32));
  k[0] &= 248;
  k[31] = (k[31] & 127) | 64;
  return k;
}

// Einstellungen aus der Sicherung für dieses Gerät. Von einem anderen Gerät (oder unbekannt): ohne Schlüssel,
// die Firmware behält dann ihren eigenen. fremd = true, wenn Schlüssel weggelassen wurden.
export function ohneFremdeSchluessel(data, chip) {
  const s = data.config?.security?.security;
  if (!s || !(s.privateKey || s.publicKey) || (chip && data.chip === chip)) return { config: data.config, fremd: false };
  const { privateKey, publicKey, ...rest } = s;
  return { config: { ...data.config, security: { ...data.config.security, security: rest } }, fremd: true };
}
