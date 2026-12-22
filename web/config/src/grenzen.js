// Was in die Felder am Gerät passt (Bytes bzw. Zahlenbereich, aus src/mesh/generated/meshtastic/*.pb.h).
// Ist ein Feld zu groß, verwirft die Firmware die ganze Einstellung ohne Meldung. Deshalb schon beim Eingeben begrenzen.
// Text/Schlüssel: Bytes · Listen: [Bytes je Wert, Anzahl] · Zahlen: { min, max }
// Datei ist in ThinkKiraM5, ThinkKiraSX und ThinkKiraGAT gleich.
const U8 = { min: 0, max: 255 };
const I8 = { min: -128, max: 127 };
const U16 = { min: 0, max: 65535 };
const GRENZEN = {
  User: { longName: 24, shortName: 4 }, // langer Name: MAX_LONG_NAME_BYTES
  "Config.DeviceConfig": { tzdef: 64 },
  "Config.PowerConfig": { deviceBatteryInaAddress: U8 },
  "Config.NetworkConfig": { wifiSsid: 32, wifiPsk: 64, ntpServer: 32, rsyslogServer: 32 },
  "Config.LoRaConfig": { bandwidth: U16, codingRate: U8, txPower: I8, channelNum: U16, ignoreIncoming: [null, 3] },
  "Config.SecurityConfig": { publicKey: 32, privateKey: 32, adminKey: [32, 3] },
  "ModuleConfig.MQTTConfig": { address: 63, username: 63, password: 31, root: 31 },
  "ModuleConfig.DetectionSensorConfig": { name: 19, monitorPin: U8 },
  "ModuleConfig.AudioConfig": { pttPin: U8, i2sWs: U8, i2sSd: U8, i2sDin: U8, i2sSck: U8 },
  "ModuleConfig.ExternalNotificationConfig": { outputVibra: U8, outputBuzzer: U8, nagTimeout: U16 },
  "ModuleConfig.CannedMessageConfig": { allowInputSource: 15 },
  "ModuleConfig.AmbientLightingConfig": { current: U8, red: U8, green: U8, blue: U8 },
  "ModuleConfig.StatusMessageConfig": { nodeStatus: 79 },
  "ModuleConfig.MeshBeaconConfig": { broadcastMessage: 60, broadcastTargets: [null, 4] },
  ChannelSettings: { psk: 32, name: 11 },
};
export const grenze = (schema, feld) => GRENZEN[schema.typeName.replace(/^meshtastic\./, "")]?.[feld];

const bytes = (t) => new TextEncoder().encode(t).length;
// Text auf höchstens max Bytes kürzen (Umlaute zählen 2, Emojis 4), ohne ein Zeichen zu zerteilen
export function aufBytes(text, max) {
  if (!max || bytes(text) <= max) return text;
  const z = [...text];
  while (bytes(z.join("")) > max) z.pop();
  return z.join("");
}
