// ThinkKira GAT – loader als eigenes ES-Modul
import { defineConfig } from "vite";

export default defineConfig({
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
