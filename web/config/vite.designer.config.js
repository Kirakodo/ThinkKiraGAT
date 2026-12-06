// ThinkKira GAT – designer als eigenes ES-Modul
import { defineConfig } from "vite";

export default defineConfig({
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
