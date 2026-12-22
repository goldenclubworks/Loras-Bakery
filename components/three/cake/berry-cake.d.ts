/** Gewachsene Torte, wie sie der Worker (public/models/berry-cake.worker.js) liefert: Netze, Lagen und Lichtbilder. */
export type GrownCake = { readonly H: unknown; readonly vbuf: Uint8Array };

type V3 = readonly [number, number, number];

/** Kamera im Raum der Torte: Zentimeter, z nach oben, Sahne bei 0, Tortenfuß bei −6. */
export type CakeView = {
  eye: V3;
  /** rechts, oben, nach vorn (Einheitsvektoren) */
  r: V3;
  u: V3;
  f: V3;
  /** Tangens des halben senkrechten Bildwinkels */
  tan: number;
  /** Versatz der Leinwandmitte gegen die Kameraachse, in halben Leinwandbreiten und -höhen */
  shift: readonly [number, number];
  /** Abstand der Schärfeebene */
  focus: number;
};

export type CakeDrawing = {
  /** zeichnet ein Bild; false, solange der Grafikspeicher fehlt */
  frame(view: CakeView): boolean;
  /** wartet, bis die Grafikkarte alles Bisherige gezeichnet hat, hier und auf Wunsch in einem zweiten Kontext */
  settled(other?: WebGL2RenderingContext): Promise<void>;
  readonly state: { detail: number; goal: number; tier: number; W: number; Ht: number; faces: number };
  dispose(): void;
};

export function createCake(
  canvas: HTMLCanvasElement,
  cake: GrownCake,
  options?: {
    /** Belichtung */
    bright?: number;
    /** Zusatzlicht, das zur Kamera gehört: rechts, oben, zum Betrachter, Stärke */
    front?: readonly [number, number, number, number];
    onLost?: () => void;
    onBack?: () => void;
  },
): Promise<CakeDrawing>;
