// Erzeugt aus einem Protobuf-Schema (bufbuild v2) automatisch ein Formular.
// So deckt der Configurator alle Meshtastic-Einstellungen ab, auch neue nach Updates.
import { ScalarType, create } from "@bufbuild/protobuf";
import { humanize, enumLabel } from "./labels.js";
import { grenze, aufBytes } from "./grenzen.js";

const INT64 = new Set([ScalarType.INT64, ScalarType.UINT64, ScalarType.FIXED64, ScalarType.SFIXED64, ScalarType.SINT64]);
const FLOATS = new Set([ScalarType.FLOAT, ScalarType.DOUBLE]);
const UINTS = new Set([ScalarType.UINT32, ScalarType.FIXED32, ScalarType.UINT64, ScalarType.FIXED64]);
// Erlaubter Bereich einer Zahl (Protokoll, bei manchen Feldern enger am Gerät)
const bereich = (scalar, g) => {
  if (FLOATS.has(scalar) || INT64.has(scalar)) return { min: UINTS.has(scalar) ? 0 : -Infinity, max: Infinity };
  return g?.max !== undefined ? g : UINTS.has(scalar) ? { min: 0, max: 0xffffffff } : { min: -0x80000000, max: 0x7fffffff };
};
const SECRET = /psk|password|privateKey/i;

const el = (tag, attrs = {}, ...kids) => {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (k === "class") e.className = v;
    else if (k.startsWith("on")) e.addEventListener(k.slice(2), v);
    else if (v !== undefined && v !== null) e.setAttribute(k, v);
  }
  for (const k of kids) if (k !== null && k !== undefined) e.append(k);
  return e;
};
export { el };

export function b64(bytes) {
  let s = "";
  for (const b of bytes ?? []) s += String.fromCharCode(b);
  return btoa(s);
}
export function unb64(text) {
  const s = atob(text.trim());
  return Uint8Array.from(s, (c) => c.charCodeAt(0));
}

function scalarInput(field, scalar, get, set, g) {
  const id = "tk-" + Math.random().toString(36).slice(2);
  let input;
  if (scalar === ScalarType.BOOL) {
    input = el("input", { type: "checkbox", id, class: "form-check-input", role: "switch" });
    input.checked = !!get();
    input.addEventListener("change", () => set(input.checked));
  } else if (scalar === ScalarType.STRING) {
    input = el("input", { type: SECRET.test(field.localName) ? "password" : "text", id, class: "form-control form-control-sm" });
    input.value = get() ?? "";
    input.addEventListener("input", () => {
      const v = aufBytes(input.value, g);
      if (v !== input.value) input.value = v;
      set(v);
    });
  } else if (scalar === ScalarType.BYTES) {
    input = el("input", { type: SECRET.test(field.localName) ? "password" : "text", id, class: "form-control form-control-sm", placeholder: "Schlüssel (Base64)" });
    input.value = b64(get());
    input.addEventListener("change", () => {
      try {
        const v = unb64(input.value);
        if (g && v.length > g) throw new Error("zu lang");
        set(v);
        input.classList.remove("is-invalid");
      } catch {
        input.classList.add("is-invalid");
      }
    });
  } else {
    input = el("input", { type: "number", id, class: "form-control form-control-sm", step: FLOATS.has(scalar) ? "any" : "1" });
    input.value = String(get() ?? 0);
    input.addEventListener("input", () => {
      const { min, max } = bereich(scalar, g);
      const n = Number(input.value);
      const gut = input.value.trim() !== "" && n >= min && n <= max && (FLOATS.has(scalar) || Number.isInteger(n));
      input.classList.toggle("is-invalid", !gut);
      if (!gut) return;
      if (INT64.has(scalar)) set(BigInt(input.value));
      else set(FLOATS.has(scalar) ? parseFloat(input.value) : parseInt(input.value, 10));
    });
  }
  return { input, id };
}

function enumInput(enumDesc, get, set) {
  const id = "tk-" + Math.random().toString(36).slice(2);
  const sel = el("select", { id, class: "form-select form-select-sm" });
  for (const v of enumDesc.values) {
    const o = el("option", { value: String(v.number) }, enumLabel(v));
    sel.append(o);
  }
  sel.value = String(get() ?? 0);
  sel.addEventListener("change", () => set(parseInt(sel.value, 10)));
  return { input: sel, id };
}

function row(label, input, id, hint) {
  if (input.type === "checkbox")
    return el("div", { class: "form-check form-switch mb-2" }, input, el("label", { class: "form-check-label", for: id }, label));
  return el(
    "div",
    { class: "mb-2" },
    el("label", { class: "form-label small mb-1", for: id }, label),
    input,
    hint ? el("div", { class: "form-text" }, hint) : null,
  );
}

// Gruppe im KeyLink-Stil (Bootstrap): fieldset mit Rahmen
export function group(title, ...kids) {
  return el(
    "fieldset",
    { class: "border rounded p-3 h-100" },
    el("legend", { class: "float-none w-auto px-1 fs-6 fw-bold" }, title),
    ...kids,
  );
}

// msg: Nachrichten-Objekt (wird direkt verändert), schema: DescMessage
export function renderMessage(schema, msg, opts = {}) {
  const box = el("div");
  for (const field of schema.fields) {
    if (field.deprecated) continue;
    if (opts.skip?.includes(field.localName)) continue;
    const label = humanize(field.localName);
    const get = () => msg[field.localName];
    const set = (v) => {
      msg[field.localName] = v;
      opts.onChange?.();
    };

    if (field.oneof) continue; // in Config-Untertypen nicht genutzt

    switch (field.fieldKind) {
      case "scalar": {
        const custom = opts.custom?.[field.localName];
        const { input, id } = custom ? custom(get, set) : scalarInput(field, field.scalar, get, set, grenze(schema, field.localName));
        const zeile = row(label, input, id);
        if (field.localName === "fixedPin") {
          // Der feste PIN gilt nur im Modus „Fester PIN“ (FIXED_PIN = 1). Das Gerät liefert aber immer 123456 mit
          const zeigen = () => zeile.classList.toggle("d-none", msg.mode !== 1);
          box.addEventListener("change", zeigen);
          zeigen();
        }
        box.append(zeile);
        break;
      }
      case "enum": {
        const { input, id } = enumInput(field.enum, get, set);
        box.append(row(label, input, id));
        break;
      }
      case "message": {
        if (!msg[field.localName]) msg[field.localName] = create(field.message);
        const fs = el(
          "fieldset",
          { class: "border rounded p-2 mb-2" },
          el("legend", { class: "float-none w-auto px-1 fs-6 fw-bold" }, label),
        );
        fs.append(renderMessage(field.message, msg[field.localName], opts));
        box.append(fs);
        break;
      }
      case "list": {
        if (field.listKind === "message") break; // z. B. Remote-Hardware-Pins: hier nicht bearbeitbar
        const id = "tk-" + Math.random().toString(36).slice(2);
        const ta = el("textarea", { id, rows: "2", class: "form-control form-control-sm", placeholder: "ein Wert pro Zeile" });
        const toText = (v) => (field.scalar === ScalarType.BYTES ? b64(v) : String(v));
        ta.value = (get() ?? []).map(toText).join("\n");
        ta.addEventListener("change", () => {
          const lines = ta.value.split("\n").map((s) => s.trim()).filter(Boolean);
          const [je, anzahl] = [grenze(schema, field.localName) ?? []].flat();
          let vals;
          try {
            if (field.listKind === "enum") vals = lines.map((s) => parseInt(s, 10));
            else if (field.scalar === ScalarType.BYTES) vals = lines.map(unb64);
            else if (field.scalar === ScalarType.STRING) vals = lines;
            else if (INT64.has(field.scalar)) vals = lines.map((s) => BigInt(s));
            else vals = lines.map(Number);
            if (vals.some((v) => Number.isNaN(v) || (je && v.length > je)) || (anzahl && vals.length > anzahl)) throw new Error("ungültig");
            ta.classList.remove("is-invalid");
          } catch {
            return ta.classList.add("is-invalid");
          }
          set(vals);
        });
        box.append(row(label, ta, id, "ein Wert pro Zeile"));
        break;
      }
      default:
        break;
    }
  }
  return box;
}

// Neuere Ja/Nein-Felder, die @meshtastic/core noch nicht kennt: stehen als „unbekanntes Feld“ in der Nachricht
const NEU = { telemetry: [[14, "Geräte-Telemetrie ins Netz senden"]] };
export function neueFelder(name, msg) {
  return (NEU[name] ?? []).map(([no, label]) => {
    const id = `tk-neu-${name}-${no}`;
    const i = el("input", { type: "checkbox", class: "form-check-input", id });
    i.checked = !!msg.$unknown?.some((u) => u.no === no && u.data[0]);
    i.addEventListener("change", () => {
      const rest = (msg.$unknown ?? []).filter((u) => u.no !== no);
      msg.$unknown = [...rest, { no, wireType: 0, data: new Uint8Array([i.checked ? 1 : 0]) }];
    });
    return el("div", { class: "form-check form-switch mb-2" }, i, el("label", { class: "form-check-label", for: id }, label));
  });
}
// Sicherung einspielen: JSON kennt das neue Feld nicht, deshalb hier wieder dazusetzen
export function mitTelemetrie(mc, an) {
  if (an && mc.payloadVariant.case === "telemetry") mc.payloadVariant.value.$unknown = [{ no: 14, wireType: 0, data: new Uint8Array([1]) }];
  return mc;
}
export const telemetrieAn = (msg) => !!msg?.$unknown?.some((u) => u.no === 14 && u.data[0]);

// Fehlermeldungen von Browser/Bibliotheken in verständliches Deutsch übersetzen.
// Eigene, schon deutsche Meldungen: throw deFehler("…")
export const deFehler = (text) => Object.assign(new Error(text), { de: true });

export function fehlerText(e) {
  if (e?.de) return e.message;
  const name = e?.name ?? "";
  const msg = String(e?.message ?? e ?? "");
  if (name === "NotFoundError" || /No port selected|User cancelled/i.test(msg)) return "Kein Gerät ausgewählt.";
  if (name === "SecurityError") return "Der Browser hat den Zugriff verweigert. Seite über https öffnen und erneut versuchen.";
  if (name === "NetworkError" || /Failed to open serial port|already open/i.test(msg))
    return "Der USB-Anschluss ist belegt. Andere Programme oder Browser-Tabs mit dem Gerät schließen und neu verbinden.";
  if (name === "InvalidStateError") return "Die Verbindung ist schon offen. Erst trennen, dann neu verbinden.";
  if (/timeout|timed out/i.test(msg)) return "Zeitüberschreitung: Das Gerät antwortet nicht. Kabel prüfen und neu verbinden.";
  if (/Bluetooth|GATT/i.test(msg)) return "Bluetooth-Verbindung fehlgeschlagen. Gerät in der Nähe? Bluetooth am Gerät an?";
  if (/Failed to connect|Couldn't sync|Invalid head of packet|Failed to read/i.test(msg))
    return "Keine Verbindung zum Bootloader. Kabel neu stecken; falls nötig die Taste beim Einstecken gedrückt halten.";
  return "Unerwarteter Fehler (" + msg + ").";
}
