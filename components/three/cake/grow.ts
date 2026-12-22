import type { GrownCake } from "./berry-cake";

/**
 * Lässt die Torte in einem Web Worker wachsen, damit die Seite dabei flüssig bleibt. Geladen werden nur Licht und Lage der
 * Früchte (knapp 0,5 MB), alle Formen entstehen im Browser. `onProgress` meldet 0..1.
 */
export function growCake(onProgress: (p: number) => void, signal: AbortSignal): Promise<GrownCake> {
  return new Promise((resolve, reject) => {
    const worker = new Worker("/models/berry-cake.worker.js");
    const end = () => worker.terminate();
    signal.addEventListener("abort", end, { once: true });
    worker.onmessage = (e: MessageEvent<{ progress?: number; cake?: GrownCake; error?: string }>) => {
      const { progress, cake, error } = e.data;
      if (progress !== undefined) onProgress(progress);
      if (cake) resolve(cake);
      if (error) reject(new Error(error));
      if (cake || error) end();
    };
    worker.onerror = (e) => {
      reject(new Error(e.message));
      end();
    };
    worker.postMessage("/models/berry-cake.bin");
  });
}
