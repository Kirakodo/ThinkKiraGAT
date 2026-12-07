// Geteilter Standort von der Live-Seite („An Gerät“ → Hauptseite?wp=breite,länge,name).
// Jedes ThinkKira-Modul der Hauptseite merkt sich den Punkt und öffnet den Reiter „Karte“; die Karte übernimmt ihn
// als Wegpunkt. Gemerkt in localStorage, falls der Reiterwechsel die Adresse (und damit ?wp=) verliert.
const KEY = "tk-wp-share";
const MAX_AGE = 15 * 60 * 1000;
export const WP_RE = /^(-?\d{1,2}(?:\.\d+)?),(-?\d{1,3}(?:\.\d+)?)(?:,(.*))?$/s;

export function rememberSharedPoint(q = new URLSearchParams(location.search).get("wp")) {
  if (q && WP_RE.test(q))
    try {
      localStorage.setItem(KEY, JSON.stringify({ q, t: Date.now() }));
    } catch (e) {}
}

function pending() {
  try {
    const v = JSON.parse(localStorage.getItem(KEY) || "null");
    if (v && Date.now() - v.t < MAX_AGE && WP_RE.test(v.q)) return v.q;
  } catch (e) {}
  return null;
}

// Punkt aus Adresse oder Speicher holen und verbrauchen → Match [_, lat, lon, name] oder null
export function takeSharedPoint() {
  rememberSharedPoint();
  const q = pending();
  try {
    localStorage.removeItem(KEY);
  } catch (e) {}
  return q ? q.match(WP_RE) : null;
}

const visible = (e) => !!(e && (e.offsetParent || e.getClientRects().length));
const OWN = "#tk-map, #tk-config, #tk-loader, #tk-overview, #tk-designer";

// Reiter „Karte“ der Seite anklicken (Bootstrap, eigene Reiter oder Links), bis die Karte sichtbar ist
export function clickMapTab(tries = 20) {
  const go = (n) => {
    if (visible(document.getElementById("tk-map"))) return;
    for (const sel of ['[role="tab"]', "a", "button", "li", "label"]) {
      const t = [...document.querySelectorAll(sel)].find((e) => /^(Karte|Map)$/i.test(e.textContent.trim()) && !e.closest(OWN));
      if (t) return t.click();
    }
    if (n > 1) setTimeout(() => go(n - 1), 300);
  };
  go(tries);
}

// Für alle Module außer der Karte: Punkt merken und zur Karte wechseln
export function openSharedPoint() {
  rememberSharedPoint();
  if (pending()) setTimeout(() => clickMapTab(), 0);
}
