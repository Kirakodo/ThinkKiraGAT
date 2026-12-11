// ThinkKira GAT – designer als eigenes ES-Modul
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
      entry: "src/designer.js",
      formats: ["es"],
      fileName: () => "thinkkira-gat-designer.js",
      cssFileName: "thinkkira-gat-designer",
    },
    rollupOptions: { output: { codeSplitting: false } },
  },
});
