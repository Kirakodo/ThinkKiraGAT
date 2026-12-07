import "../src/shim.js";
import "./mock-device.js";
// Testseite: #tk-gat-map (Karte & Wegpunkte) oder #tk-gat-config (Konfigurator)
if (document.getElementById("tk-gat-map")) import("../src/map-main.js");
else import("../src/config.js");
