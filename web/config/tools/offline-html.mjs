// Baut dist/thinkkira-gat-designer.html: eine einzelne Datei, die ohne Internet funktioniert (JS eingebettet).
// SPDX-License-Identifier: GPL-3.0-only
import { readFileSync, writeFileSync } from "node:fs";
const js = readFileSync(new URL("../dist/thinkkira-gat-designer.js", import.meta.url), "utf8").replace(/<\/script/gi, "<\\/script");
const html = `<!doctype html>
<html lang="de">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>ThinkKira GAT Designer</title>
<link rel="stylesheet" href="https://cdn.jsdelivr.net/npm/bootstrap@5.3.8/dist/css/bootstrap.min.css">
<link rel="stylesheet" href="https://cdnjs.cloudflare.com/ajax/libs/font-awesome/6.7.2/css/all.min.css">
</head>
<body>
<main class="container-fluid py-4">
<h1 class="h4 mb-3">ThinkKira GAT Designer</h1>
<div id="tk-gat-designer"></div>
</main>
<script type="module">
${js}
</script>
</body>
</html>
`;
writeFileSync(new URL("../dist/thinkkira-gat-designer.html", import.meta.url), html);
console.log("dist/thinkkira-gat-designer.html", html.length, "Bytes");
