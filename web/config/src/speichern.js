// ThinkKira – sicher speichern: Befehle abschicken, ohne auf nie kommende Bestätigungen zu warten, und die offene Seite
// schützen, solange dort jemand tippt, klickt oder etwas geändert hat. Datei ist in ThinkKiraM5, ThinkKiraSX und ThinkKiraGAT gleich.
// SPDX-License-Identifier: GPL-3.0-only

const KIRA_PORT = 287;
const warte = (ms) => new Promise((r) => setTimeout(r, ms));

// Wartet, bis alle Pakete zum Gerät geschrieben sind. false: Gerät nimmt nichts an
export async function geschrieben(device, ms = 15000) {
  const t0 = Date.now();
  while (device.queue?.queue?.some((q) => !q.sent)) {
    if (Date.now() - t0 > ms) return false;
    await warte(50);
  }
  return true;
}

// ThinkKira-Befehl senden. true, sobald er zum Gerät geschrieben ist. Eine Empfangsbestätigung gibt es dafür nicht:
// das Versprechen von sendPacket() endet erst nach 60 s mit „Timeout“, obwohl der Befehl längst angekommen ist.
export async function kiraBefehl(device, cmd) {
  const daten = new TextEncoder().encode(cmd);
  if (!device || daten.length > 233) return false; // mehr passt nicht in ein Paket
  let fehler = null;
  device.sendPacket(daten, KIRA_PORT, "self", 0, false, false).catch((e) => (fehler = e instanceof Error ? e : null));
  return (await geschrieben(device)) && !fehler;
}

// Schutz der offenen Seite vor dem Neuzeichnen durch Gerätepakete
export function seitenSchutz() {
  let wurzel = null;
  let gedrueckt = false;
  let geaendert = false;
  const eigen = (e) => !e.closest?.(".tk-e-links, .tk-msg-input");
  const merken = (e) => eigen(e.target) && e.target.type !== "file" && (geaendert = true);
  return {
    an(root) {
      if (wurzel === root) return;
      wurzel = root;
      root.addEventListener("input", merken);
      root.addEventListener("change", merken);
      root.addEventListener("pointerdown", () => (gedrueckt = true));
      for (const n of ["pointerup", "pointercancel"]) window.addEventListener(n, () => setTimeout(() => (gedrueckt = false), 50));
    },
    // Seite wurde bewusst neu aufgebaut: es gibt keine offenen Änderungen mehr
    frei: () => (geaendert = false),
    get gedrueckt() {
      return gedrueckt;
    },
    get geaendert() {
      return geaendert;
    },
    // Steht der Cursor in einem Feld oder ist eine Auswahl offen?
    get tippt() {
      const a = document.activeElement;
      return !!wurzel?.contains(a) && eigen(a) && (/^(TEXTAREA|SELECT)$/.test(a.tagName) || (a.tagName === "INPUT" && !/^(checkbox|radio|file|button)$/.test(a.type)));
    },
  };
}
