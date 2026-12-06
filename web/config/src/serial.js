// ThinkKira – USB-Verbindung (Web Serial), die beim Trennen den Anschluss wirklich schließt.
// Die Meshtastic-Bibliothek (transport-web-serial 0.2.5) hält beim Trennen den Lesestrom des Ports gesperrt:
// port.close() schlägt dann fehl, und das nächste Verbinden meldet „The port is already open“ – bis das
// USB-Kabel gezogen wird. Hier behalten wir den Leser, brechen ihn beim Trennen ab und schließen dann den Port.
// SPDX-License-Identifier: GPL-3.0-only
import { Types, Utils } from "@meshtastic/core";

const open = new Map(); // SerialPort → TransportSerial (offene Verbindungen dieser Seite)

// Port öffnen; ist er von einer früheren Verbindung dieser Seite noch offen, diese zuerst sauber schließen
async function openPort(port, baudRate) {
  if (port.readable || port.writable) {
    await open.get(port)?.disconnect();
    await closePort(port);
  }
  await port.open({ baudRate });
}

// Port schließen, auch wenn noch Ströme gesperrt sind (so gut es geht); Fehler werden geschluckt
export async function closePort(port) {
  if (!port) return;
  try {
    if (port.readable && !port.readable.locked) await port.readable.cancel().catch(() => {});
    if (port.writable && !port.writable.locked) await port.writable.abort().catch(() => {});
    if (port.readable || port.writable) await port.close();
  } catch {}
}

export class TransportSerial {
  static async create(baudRate = 115200) {
    const port = await navigator.serial.requestPort();
    await openPort(port, baudRate);
    return new TransportSerial(port);
  }
  static async createFromPort(port, baudRate = 115200) {
    await openPort(port, baudRate);
    return new TransportSerial(port);
  }

  constructor(port) {
    if (!port.readable || !port.writable) throw new Error("Stream not accessible");
    this.connection = port;
    this.lastStatus = Types.DeviceStatusEnum.DeviceDisconnected;
    this.closingByUser = false;
    this.abort = new AbortController();
    open.set(port, this);
    const toDev = Utils.toDeviceStream();
    this.pipe = toDev.readable.pipeTo(port.writable, { signal: this.abort.signal }).catch(() => {
      if (!this.abort.signal.aborted) this.emitStatus(Types.DeviceStatusEnum.DeviceDisconnected, "write-error");
    });
    this._toDevice = toDev.writable;
    this._fromDevice = new ReadableStream({
      start: async (ctrl) => {
        this.ctrl = ctrl;
        this.emitStatus(Types.DeviceStatusEnum.DeviceConnecting);
        this.reader = port.readable.pipeThrough(Utils.fromDeviceStream()).getReader();
        this.onOsDisconnect = (ev) => ev.port === port && this.emitStatus(Types.DeviceStatusEnum.DeviceDisconnected, "serial-disconnected");
        navigator.serial.addEventListener("disconnect", this.onOsDisconnect);
        this.emitStatus(Types.DeviceStatusEnum.DeviceConnected);
        try {
          for (;;) {
            const { value, done } = await this.reader.read();
            if (done) break;
            ctrl.enqueue(value);
          }
          ctrl.close();
        } catch (e) {
          if (!this.closingByUser) {
            this.emitStatus(Types.DeviceStatusEnum.DeviceDisconnected, "read-error");
            try {
              ctrl.error(e instanceof Error ? e : new Error(String(e)));
            } catch {}
          }
        } finally {
          try {
            this.reader.releaseLock();
          } catch {}
          navigator.serial.removeEventListener("disconnect", this.onOsDisconnect);
        }
      },
      cancel: () => this.disconnect(),
    });
  }

  get toDevice() {
    return this._toDevice;
  }
  get fromDevice() {
    return this._fromDevice;
  }

  emitStatus(status, reason) {
    if (status === this.lastStatus) return;
    this.lastStatus = status;
    try {
      this.ctrl?.enqueue({ type: "status", data: { status, reason } });
    } catch {}
  }

  // Schreiben abbrechen, Leser abbrechen (gibt den Lesestrom des Ports frei), Port schließen. Hängt nie länger als ~3 s.
  async disconnect() {
    if (this.closed) return this.closed;
    this.closingByUser = true;
    const port = this.connection;
    this.closed = (async () => {
      const step = (p) => Promise.race([Promise.resolve(p).catch(() => {}), new Promise((r) => setTimeout(r, 1500))]);
      this.abort.abort();
      await step(this.reader?.cancel());
      await step(this.pipe);
      await step(closePort(port));
      open.delete(port);
      this.emitStatus(Types.DeviceStatusEnum.DeviceDisconnected, "user");
    })();
    return this.closed;
  }
}
