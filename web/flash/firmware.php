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
