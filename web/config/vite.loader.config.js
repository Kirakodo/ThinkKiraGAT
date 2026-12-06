// ThinkKira GAT – loader als eigenes ES-Modul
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
      entry: "src/loader.js",
      formats: ["es"],
      fileName: () => "thinkkira-gat-loader.js",
      cssFileName: "thinkkira-gat-loader",
    },
    rollupOptions: { output: { codeSplitting: false } },
  },
});
