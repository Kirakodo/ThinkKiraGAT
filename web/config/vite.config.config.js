// ThinkKira GAT – Konfigurator als eigenes ES-Modul + CSS
import { defineConfig } from "vite";
import { nodeShims } from "./src/node-shims/alias.js";

export default defineConfig({
  resolve: { alias: nodeShims },
  base: "./",
  build: {
    outDir: "dist",
    emptyOutDir: false,
    cssCodeSplit: false,
    lib: {
      entry: "src/config.js",
      formats: ["es"],
      fileName: () => "thinkkira-gat-config.js",
      cssFileName: "thinkkira-gat-config",
    },
    rollupOptions: { output: { codeSplitting: false } },
  },
});
