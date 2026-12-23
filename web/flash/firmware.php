<?php
// ThinkKira GAT562 – Firmware-Proxy für Loader und Designer auf devsven.de.
// Holt Firmware, Loader, Konfigurator und Designer serverseitig aus dem neuesten GitHub-Release, weil der Browser
// GitHub-Downloads wegen CORS nicht direkt laden darf. Nichts liegt dauerhaft auf dem Webserver:
// nur ein Zwischenspeicher im System-Temp.
// SPDX-License-Identifier: GPL-3.0-only

const TK_REPO = 'Kirakodo/ThinkKiraGAT';
const TK_LATEST_SECONDS = 60;     // wie oft nach einem neuen Release geschaut wird
const TK_FIXED_SECONDS = 604800;  // Dateien einer bestimmten Version ändern sich nicht

const TK_ASSETS = [
    'manifest.json'               => 'application/json',
    'thinkkira-gat.uf2'           => 'application/octet-stream',
    'thinkkira-gat-ota.zip'       => 'application/zip',
    'thinkkira-gat-erase.uf2'     => 'application/octet-stream',
    'thinkkira-gat-loader.js'     => 'text/javascript; charset=utf-8',
    'thinkkira-gat-loader.css'    => 'text/css; charset=utf-8',
    'thinkkira-gat-designer.js'   => 'text/javascript; charset=utf-8',
    'thinkkira-gat-config.js'     => 'text/javascript; charset=utf-8',
    'thinkkira-gat-config.css'    => 'text/css; charset=utf-8',
    'thinkkira-gat-designer.html' => 'text/html; charset=utf-8',
    'thinkkira-gat-map.js'        => 'text/javascript; charset=utf-8',
];

// Tag des neuesten Releases (z. B. v0.1.0), ohne API-Limit über die Weiterleitung von /releases/latest
function tk_latest_tag($dir)
{
    $f = $dir . '/latest-tag';
    if (is_file($f) && filemtime($f) >= time() - TK_LATEST_SECONDS) {
        return trim(file_get_contents($f));
    }
    $ch = curl_init('https://github.com/' . TK_REPO . '/releases/latest');
    curl_setopt_array($ch, [CURLOPT_RETURNTRANSFER => true, CURLOPT_NOBODY => true, CURLOPT_FOLLOWLOCATION => false, CURLOPT_TIMEOUT => 15, CURLOPT_USERAGENT => 'ThinkKira-Flasher']);
    curl_exec($ch);
    $loc = (string) curl_getinfo($ch, CURLINFO_REDIRECT_URL);
    curl_close($ch);
    if (preg_match('#/releases/tag/(v\d+\.\d+\.\d+)$#', $loc, $m)) {
        file_put_contents($f, $m[1]);
        return $m[1];
    }
    return is_file($f) ? trim(file_get_contents($f)) : null; // GitHub nicht erreichbar: letzter bekannter Stand
}

// Wetter für den Konfigurator (Seite „Wetter“): fragt den eigenen WeatherNow-Server (format=kira) und gibt nur die
// Kurzzeile „W1|…“ zurück. POST JSON {server, token, lat, lon} oder {server, token, ort}.
// 15.12.2026 Schutz gegen Missbrauch als Sprungbrett (SSRF): nur https, der Name muss ausschließlich auf öffentliche Adressen
// zeigen (keine privaten, lokalen oder reservierten, auch nicht IPv4 in IPv6), die geprüfte IP wird per CURLOPT_RESOLVE
// festgehalten (kein Umschwenken zwischen Prüfung und Abruf), keine Weiterleitungen.
// GRENZE: Der WeatherNow-Server hat ein selbst erstelltes Zertifikat, deshalb bleibt die Zertifikatsprüfung aus.
// Wer die Verbindung zwischen Strato und dem Wetter-Server mitlesen/umleiten kann, könnte Token und Antwort sehen.
if (!function_exists('tk_wetter_ips')) {
    /** Öffentliche IPs des Hosts oder null, sobald eine Adresse privat, lokal oder reserviert ist (oder keine da ist). */
    function tk_wetter_ips(string $host): ?array
    {
        $ips = [];
        if (filter_var($host, FILTER_VALIDATE_IP)) {
            $ips[] = $host;
        } else {
            foreach ((array) @dns_get_record($host, DNS_A | DNS_AAAA) as $r) {
                if (!empty($r['ip'])) $ips[] = $r['ip'];
                if (!empty($r['ipv6'])) $ips[] = $r['ipv6'];
            }
            if (!$ips) $ips = (array) @gethostbynamel($host);
        }
        $flags = FILTER_FLAG_NO_PRIV_RANGE | FILTER_FLAG_NO_RES_RANGE | (defined('FILTER_FLAG_GLOBAL_RANGE') ? FILTER_FLAG_GLOBAL_RANGE : 0);
        $ok = [];
        foreach (array_unique($ips) as $ip) {
            $bin = @inet_pton($ip);
            if ($bin === false) return null;
            // IPv4 in IPv6 (::ffff:a.b.c.d und ::a.b.c.d) als IPv4 prüfen
            if (strlen($bin) === 16 && strncmp($bin, str_repeat("\0", 10), 10) === 0 && in_array(substr($bin, 10, 2), ["\xff\xff", "\0\0"], true))
                $ip4 = inet_ntop(substr($bin, 12));
            else
                $ip4 = null;
            if (!filter_var($ip, FILTER_VALIDATE_IP, $flags) || ($ip4 !== null && !filter_var($ip4, FILTER_VALIDATE_IP, $flags)))
                return null;
            $ok[] = $ip;
        }
        return $ok ?: null;
    }
}
if (isset($_GET['weather'])) {
    header('Content-Type: text/plain; charset=utf-8');
    header('Cache-Control: no-store');
    $in = json_decode((string) file_get_contents('php://input'), true);
    $server = rtrim((string) ($in['server'] ?? ''), '/');
    $token = (string) ($in['token'] ?? '');
    $lat = (float) ($in['lat'] ?? 0);
    $lon = (float) ($in['lon'] ?? 0);
    $ort = trim((string) ($in['ort'] ?? ''));
    $ort = strlen($ort) > 120 ? '' : $ort;
    if (!preg_match('#^https://[A-Za-z0-9.\-]+(:\d{1,5})?$#', $server) || !preg_match('/^[A-Za-z0-9_\-]{8,100}$/', $token)
        || abs($lat) > 90 || abs($lon) > 180 || ($lat == 0 && $lon == 0 && $ort === '')) {
        http_response_code(400);
        exit('Server-Adresse (nur https://), Token oder Ort fehlt');
    }
    $host = strtolower((string) parse_url($server, PHP_URL_HOST));
    $port = (int) (parse_url($server, PHP_URL_PORT) ?: 443);
    $ips = ($host !== '' && $port >= 1 && $port <= 65535) ? tk_wetter_ips($host) : null;
    if (!$ips) {
        http_response_code(400);
        exit('Server-Adresse nicht erlaubt (nur öffentliche Adressen)');
    }
    $fest = strpos($ips[0], ':') !== false ? '[' . $ips[0] . ']' : $ips[0];
    $ch = curl_init($server . '/api/v1/weather?format=kira&' . ($ort !== '' ? 'ort=' . rawurlencode($ort) : 'lat=' . round($lat, 4) . '&lon=' . round($lon, 4)));
    curl_setopt_array($ch, [
        CURLOPT_RETURNTRANSFER => true,
        CURLOPT_FOLLOWLOCATION => false,
        CURLOPT_RESOLVE => [$host . ':' . $port . ':' . $fest],   // genau die geprüfte IP nutzen
        CURLOPT_PROTOCOLS => CURLPROTO_HTTPS,
        CURLOPT_TIMEOUT => 30,
        CURLOPT_SSL_VERIFYPEER => false,   // selbst erstelltes Zertifikat (siehe GRENZE oben)
        CURLOPT_SSL_VERIFYHOST => 0,
        CURLOPT_HTTPHEADER => ['Authorization: Bearer ' . $token],
        CURLOPT_USERAGENT => 'ThinkKira-GAT',
    ]);
    $data = curl_exec($ch);
    $status = curl_getinfo($ch, CURLINFO_HTTP_CODE);
    curl_close($ch);
    if ($data === false || $status === 0) {
        http_response_code(502);
        exit('WeatherNow-Server nicht erreichbar');
    }
    if ($status === 401 || $status === 429) {
        http_response_code(403);
        exit($status === 401 ? 'API-Token falsch' : 'Zu viele Fehlversuche, später nochmal');
    }
    if ($status === 404 && $ort !== '') {
        http_response_code(404);
        exit('Ort nicht gefunden');
    }
    if ($status !== 200 || strncmp($data, 'W1|', 3) !== 0) {
        http_response_code(502);
        exit('Antwort ungültig (HTTP ' . $status . '), WeatherNow-Server ab 1.3.1 nötig');
    }
    exit(substr($data, 0, 300));
}

$asset = $_GET['asset'] ?? '';
$release = 'latest/download';
$url = null;
$transform = null;
$cacheKey = null;
$ttl = TK_LATEST_SECONDS;
$cacheDir = sys_get_temp_dir() . '/thinkkira-gat-fw';
if (!is_dir($cacheDir)) {
    @mkdir($cacheDir, 0700, true);
}

if (isset($_GET['releases'])) {
    // Liste der Versionen für die Auswahl im Loader (Atom-Feed: kein API-Limit)
    $asset = 'releases.json';
    $url = 'https://github.com/' . TK_REPO . '/releases.atom';
    $mime = 'application/json; charset=utf-8';
    $ttl = TK_LATEST_SECONDS * 2;
    $transform = function ($data) {
        $list = [];
        $xml = @simplexml_load_string($data);
        foreach ($xml ? $xml->entry : [] as $e) {
            $href = (string) $e->link['href'];
            if (preg_match('#/releases/tag/(v\d+\.\d+\.\d+)$#', $href, $m)) {
                $list[] = ['tag' => $m[1], 'date' => substr((string) $e->updated, 0, 10)];
            }
        }
        return json_encode($list);
    };
} elseif (isset($_GET['tag'])) {
    // ältere Version: ?tag=v0.1.0&asset=thinkkira-gat.uf2
    if (!preg_match('/^v\d+\.\d+\.\d+$/', $_GET['tag']) || !in_array($asset, ['manifest.json', 'thinkkira-gat.uf2', 'thinkkira-gat-ota.zip'], true)) {
        http_response_code(404);
        exit('unbekannte Version');
    }
    $release = 'download/' . $_GET['tag'];
    $mime = TK_ASSETS[$asset];
    $cacheKey = $_GET['tag'] . '-' . $asset;
    $ttl = TK_FIXED_SECONDS;
} elseif (array_key_exists($asset, TK_ASSETS)) {
    // immer die Dateien des aktuell neuesten Releases: Version und Firmware passen so garantiert zusammen
    $mime = TK_ASSETS[$asset];
    $tag = tk_latest_tag($cacheDir);
    if ($tag) {
        $release = 'download/' . $tag;
        $cacheKey = $tag . '-' . $asset;
        $ttl = TK_FIXED_SECONDS;
    }
} else {
    http_response_code(404);
    exit('unbekannte Datei');
}

$cacheFile = $cacheDir . '/' . ($cacheKey ?? $asset);

if (!is_file($cacheFile) || filemtime($cacheFile) < time() - $ttl) {
    $url = $url ?? 'https://github.com/' . TK_REPO . '/releases/' . $release . '/' . rawurlencode($asset);
    $ch = curl_init($url);
    curl_setopt_array($ch, [
        CURLOPT_RETURNTRANSFER => true,
        CURLOPT_FOLLOWLOCATION => true,
        CURLOPT_MAXREDIRS => 5,
        CURLOPT_TIMEOUT => 60,
        CURLOPT_USERAGENT => 'ThinkKira-Flasher',
    ]);
    $data = curl_exec($ch);
    $status = curl_getinfo($ch, CURLINFO_HTTP_CODE);
    curl_close($ch);

    if ($data === false || $status !== 200) {
        if (!is_file($cacheFile)) {
            http_response_code(502);
            exit('GitHub-Release nicht erreichbar');
        }
    } else {
        if ($transform) {
            $data = $transform($data);
        }
        file_put_contents($cacheFile . '.tmp', $data);
        rename($cacheFile . '.tmp', $cacheFile);
    }
}

header('Content-Type: ' . $mime);
header('Content-Length: ' . filesize($cacheFile));
header('Cache-Control: no-cache');
if (isset($_GET['download'])) {
    header('Content-Disposition: attachment; filename="' . basename($asset) . '"');
}
readfile($cacheFile);
