// ThinkKira GAT – Firmware per USB ohne Knopfdruck aufspielen (Nordic-Legacy-DFU über Web Serial, wie adafruit-nrfutil).
// Ablauf: Anschluss mit 1200 Baud öffnen und DTR fallen lassen („1200-Baud-Touch“) → das Gerät springt in den
// Bootloader (serieller DFU-Modus) → dort die DFU-ZIP (manifest.json + .bin + .dat) in HCI/SLIP-Paketen senden.
// Protokoll nachgebaut nach adafruit-nrfutil 0.5.3 (nordicsemi/dfu/dfu_transport_serial.py).
// SPDX-License-Identifier: GPL-3.0-only

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
export const BOOT_VID = 0x239a; // Adafruit-Bootloader (auch RAK4631/GAT562)

// ---------- ZIP lesen (nur das Nötigste: Zentralverzeichnis, „stored“ und „deflate“) ----------
export async function unzip(buf) {
  const u8 = new Uint8Array(buf);
  const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
  let eocd = -1;
  for (let i = u8.length - 22; i >= Math.max(0, u8.length - 65557); i--)
    if (dv.getUint32(i, true) === 0x06054b50) {
      eocd = i;
      break;
    }
  if (eocd < 0) throw new Error("ZIP-Datei kaputt");
  const count = dv.getUint16(eocd + 10, true);
  let p = dv.getUint32(eocd + 16, true);
  const files = {};
  for (let n = 0; n < count; n++) {
    if (dv.getUint32(p, true) !== 0x02014b50) throw new Error("ZIP-Verzeichnis kaputt");
    const method = dv.getUint16(p + 10, true);
    const csize = dv.getUint32(p + 20, true);
    const nlen = dv.getUint16(p + 28, true),
      xlen = dv.getUint16(p + 30, true),
      clen = dv.getUint16(p + 32, true);
    const local = dv.getUint32(p + 42, true);
    const name = new TextDecoder().decode(u8.subarray(p + 46, p + 46 + nlen));
    const lstart = local + 30 + dv.getUint16(local + 26, true) + dv.getUint16(local + 28, true);
    const raw = u8.subarray(lstart, lstart + csize);
    if (method === 0) files[name] = raw.slice();
    else if (method === 8) files[name] = new Uint8Array(await new Response(new Blob([raw]).stream().pipeThrough(new DecompressionStream("deflate-raw"))).arrayBuffer());
    else throw new Error("ZIP-Verfahren nicht unterstützt");
    p += 46 + nlen + xlen + clen;
  }
  return files;
}

// Aus der DFU-ZIP die Anwendung (bin + dat) holen
export async function readDfuZip(buf) {
  const files = await unzip(buf);
  const man = JSON.parse(new TextDecoder().decode(files["manifest.json"]));
  const app = man.manifest?.application;
  if (!app) throw new Error("In der ZIP ist keine Anwendung.");
  return { bin: files[app.bin_file], dat: files[app.dat_file] };
}

// ---------- HCI/SLIP ----------
function crc16(data, crc = 0xffff) {
  for (const b of data) {
    crc = ((crc >> 8) & 0xff) | ((crc << 8) & 0xff00);
    crc ^= b;
    crc ^= (crc & 0xff) >> 4;
    crc ^= (crc << 8) << 4;
    crc ^= ((crc & 0xff) << 4) << 1;
    crc &= 0xffff;
  }
  return crc & 0xffff;
}
const i32 = (v) => [v & 0xff, (v >>> 8) & 0xff, (v >>> 16) & 0xff, (v >>> 24) & 0xff];

class Hci {
  seq = 0;
  packet(payload) {
    this.seq = (this.seq + 1) % 8;
    const len = payload.length;
    const h = [this.seq | (((this.seq + 1) % 8) << 3) | (1 << 6) | (1 << 7), 14 | ((len & 0x0f) << 4), (len & 0x0ff0) >> 4, 0];
    h[3] = (~(h[0] + h[1] + h[2]) + 1) & 0xff;
    const body = [...h, ...payload];
    const c = crc16(body);
    body.push(c & 0xff, (c >> 8) & 0xff);
    const out = [0xc0];
    for (const b of body) {
      if (b === 0xc0) out.push(0xdb, 0xdc);
      else if (b === 0xdb) out.push(0xdb, 0xdd);
      else out.push(b);
    }
    out.push(0xc0);
    return new Uint8Array(out);
  }
}

// Gerät in den Bootloader schicken: Port mit 1200 Baud öffnen, DTR aus, schließen
export async function touch1200(port) {
  try {
    if (port.readable || port.writable) await port.close().catch(() => {});
    await port.open({ baudRate: 1200 });
    await sleep(100);
    await port.setSignals({ dataTerminalReady: false, requestToSend: false }).catch(() => {});
    await sleep(100);
    await port.close().catch(() => {});
  } catch (e) {
    // manche Geräte trennen sich schon beim Öffnen: dann hat es geklappt
    if (!/disconnected|lost|NetworkError/i.test(String(e?.message || e))) throw e;
  }
}

// Auf den Bootloader-Anschluss warten (schon freigegeben = ohne neue Auswahl)
export async function waitBootPort(ms = 8000) {
  const t0 = Date.now();
  while (Date.now() - t0 < ms) {
    const ports = await navigator.serial.getPorts();
    const p = ports.find((x) => {
      const i = x.getInfo?.() ?? {};
      return i.usbVendorId === BOOT_VID && (i.usbProductId & 0x8000) === 0; // Bootloader: PID ohne 0x8000
    });
    if (p) return p;
    await sleep(400);
  }
  return null;
}

// DFU senden. onProgress(0..100)
export async function flashDfu(port, { bin, dat }, onProgress = () => {}) {
  await port.open({ baudRate: 115200 });
  await sleep(100);
  const writer = port.writable.getWriter();
  const reader = port.readable.getReader();
  let rx = [];
  let reading = true;
  const pump = (async () => {
    try {
      while (reading) {
        const { value, done } = await reader.read();
        if (done) break;
        if (value) rx.push(...value);
      }
    } catch {}
  })();
  // Bestätigung lesen: Rahmen C0 … C0, Ack-Nummer in Bit 3–5 des ersten Bytes. -1 = keine Antwort
  const ack = async (timeout = 3000) => {
    const t0 = Date.now();
    for (;;) {
      const s = rx.indexOf(0xc0);
      const e = s >= 0 ? rx.indexOf(0xc0, s + 1) : -1;
      if (e > s + 1) {
        const f = rx.slice(s + 1, e);
        rx = rx.slice(e + 1);
        const b0 = f[0] === 0xdb ? (f[1] === 0xdc ? 0xc0 : 0xdb) : f[0];
        return (b0 >> 3) & 7;
      }
      if (e === s + 1) rx = rx.slice(e); // leerer Rahmen: zweites C0 ist der Anfang des nächsten
      if (Date.now() - t0 > timeout) return -1;
      await sleep(5);
    }
  };
  const hci = new Hci();
  // Paket senden und auf die passende Bestätigung warten; sonst bis zu 3-mal wiederholen (gleiche Nummer:
  // der Bootloader nimmt ein schon angekommenes Paket nicht doppelt)
  const send = async (payload, timeout) => {
    const pkt = hci.packet(payload);
    const want = (hci.seq + 1) % 8;
    for (let n = 0; n < 4; n++) {
      rx = [];
      await writer.write(pkt);
      const a = await ack(timeout);
      if (a === want) return;
    }
    throw new Error("Das Gerät hat ein Datenpaket nicht bestätigt. Bitte nochmal „Installieren / Aktualisieren“ klicken.");
  };
  try {
    const total = bin.length;
    const eraseMs = Math.max(500, (Math.floor(total / 4096) + 1) * 89.7);
    // Start: Modus 4 = Anwendung, Größen SoftDevice 0, Bootloader 0, Anwendung
    await send([...i32(3), ...i32(4), ...i32(0), ...i32(0), ...i32(total)], 5000);
    await sleep(eraseMs);
    await send([...i32(1), ...dat, 0, 0], 5000);
    const PAGE_WRITE = 102.4; // ms je 4 KB
    const n = Math.ceil(total / 512);
    for (let k = 0; k < n; k++) {
      await send([...i32(4), ...bin.subarray(k * 512, (k + 1) * 512)]);
      if (k % 8 === 0) await sleep(PAGE_WRITE);
      onProgress(Math.round(((k + 1) * 100) / n));
    }
    await sleep(PAGE_WRITE);
    await send(i32(5), 5000);
    await sleep(eraseMs + (Math.floor(total / 4096) + 1) * PAGE_WRITE);
  } finally {
    reading = false;
    try {
      await reader.cancel();
    } catch {}
    reader.releaseLock();
    writer.releaseLock();
    await pump;
    await port.close().catch(() => {});
  }
}
