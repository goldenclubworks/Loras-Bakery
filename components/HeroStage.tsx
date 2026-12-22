"use client";

import dynamic from "next/dynamic";
import Image from "next/image";
import { useCallback, useEffect, useRef, useState } from "react";
import { drag } from "@/lib/pointer";
import { photos } from "@/lib/photos";
import type { GrownCake } from "./three/cake/berry-cake";
import { growCake } from "./three/cake/grow";

const HeroScene = dynamic(() => import("./three/HeroScene"), { ssr: false });

function canRun3d() {
  if (typeof window === "undefined") return false;
  if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) return false;
  const nav = navigator as Navigator & { connection?: { saveData?: boolean; effectiveType?: string } };
  if (nav.connection?.saveData || /(^|-)2g|3g/.test(nav.connection?.effectiveType ?? "")) return false;
  if (!window.Worker || !window.DecompressionStream) return false;
  try {
    return !!document.createElement("canvas").getContext("webgl2");
  } catch {
    return false;
  }
}

/**
 * Die 3D-Torte aus dem Hero. Das Foto der Torte (freigestellt) steht sofort da, die 3D-Torte wächst erst nach
 * dem ersten Bild im Hintergrund und löst das Foto ab, sobald sie fertig ist; sie beginnt in genau derselben Haltung. Ohne WebGL, mit
 * reduzierter Bewegung oder Datensparmodus bleibt es beim Foto. Die Torte dreht sich ganz langsam, Ziehen dreht sie.
 */
export default function HeroStage({ children }: { children?: React.ReactNode }) {
  const photo = photos["cake-cutout"];
  const root = useRef<HTMLDivElement>(null);
  const last = useRef(0);
  const [cake, setCake] = useState<GrownCake | null>(null);
  const [ready, setReady] = useState(false);
  const [load, setLoad] = useState<number | null>(null);
  const [visible, setVisible] = useState(true);

  useEffect(() => {
    if (!canRun3d()) return;
    const ctl = new AbortController();
    let timer = 0;
    const start = () => {
      setLoad(0.01);
      growCake(setLoad, ctl.signal)
        .then(setCake)
        .catch(() => setLoad(null));
    };
    // Die Seite zuerst: die Torte startet nach dem Laden der Seite, kurz nachdem der Preloader den Vorhang hebt.
    // Bis sie fertig ist, steht das Foto der Torte da und ein feiner Fortschrittsbalken zeigt den Stand.
    const arm = () => {
      timer = window.setTimeout(start, 900);
    };
    if (document.readyState === "complete") arm();
    else window.addEventListener("load", arm, { once: true });
    return () => {
      clearTimeout(timer);
      window.removeEventListener("load", arm);
      ctl.abort();
    };
  }, []);

  useEffect(() => {
    const el = root.current;
    if (!el) return;
    const io = new IntersectionObserver(([e]) => setVisible(e.isIntersecting), { rootMargin: "80px" });
    io.observe(el);
    const vis = () => setVisible(!document.hidden);
    document.addEventListener("visibilitychange", vis);
    return () => {
      io.disconnect();
      document.removeEventListener("visibilitychange", vis);
    };
  }, []);

  const onReady = useCallback(() => setReady(true), []);
  const onLost = useCallback(() => {
    setLoad(null);
    setReady(false);
  }, []);
  const onFail = useCallback(() => {
    setLoad(null);
    setCake(null);
  }, []);
  // Foto und CSS-Vorhang bleiben stehen, bis die 3D-Bühne ganz eingeblendet ist: so scheint beim Wechsel nichts durch
  const swap = ready ? "900ms" : "0ms";
  const mobile = typeof navigator !== "undefined" && /Android|iPhone|iPad/i.test(navigator.userAgent);

  return (
    <div className="relative mx-auto w-full max-w-[600px] max-sm:w-[84%] lg:ml-auto">
      {/* weißer Bilderrahmen um Bogen, Vorhang und Torte, dahinter eine dünne Versatzlinie */}
      <div aria-hidden className="stage-echo fade-in" style={{ "--d": "0.1s" } as React.CSSProperties} />
      <div aria-hidden className="stage-frame fade-in" style={{ "--d": "0.1s" } as React.CSSProperties} />

      {/* Bühne: solange das 3D lädt (oder ohne WebGL) hängt hier der CSS-Vorhang im Bogen */}
      <div className="fade-in relative aspect-[3/4]" style={{ "--d": "0.1s" } as React.CSSProperties}>
        <div
          className="curtain absolute inset-0 overflow-hidden rounded-t-[999px] transition-opacity duration-300"
          style={{ opacity: ready ? 0 : 1, transitionDelay: swap }}
        />
      </div>

      {/* Leinwand: Bogenbreite × 1,06, vom Scheitel (−2 %) bis unter den Teller (+14 %) */}
      <div
        ref={root}
        className={`absolute bottom-[-14%] left-1/2 top-[-2%] w-[106%] -translate-x-1/2 ${ready ? "cursor-grab active:cursor-grabbing" : ""}`}
        style={{ pointerEvents: ready ? "auto" : "none", touchAction: "pan-y" }}
        onPointerDown={(e) => {
          drag.dragging = true;
          drag.yaw = 0;
          last.current = e.clientX;
          e.currentTarget.setPointerCapture(e.pointerId);
        }}
        onPointerMove={(e) => {
          if (!drag.dragging) return;
          drag.yaw += (e.clientX - last.current) * 0.011;
          last.current = e.clientX;
        }}
        onPointerUp={() => {
          drag.dragging = false;
        }}
        onPointerCancel={() => {
          drag.dragging = false;
        }}
      >
        {/* Foto der Torte: sofort da, wird vom 3D-Modell abgelöst. Gleiche Größe wie die 3D-Torte: der Teller steht ganz im Rahmen */}
        <div className="fade-in absolute inset-x-[7.15%] bottom-[13.8%] aspect-square" style={{ "--d": "0.25s" } as React.CSSProperties}>
          <Image
            src={photo.src}
            alt={photo.alt}
            fill
            loading="eager"
            fetchPriority="high"
            sizes="(min-width: 1024px) 34vw, (min-width: 640px) 490px, 76vw"
            className="object-contain drop-shadow-[0_34px_34px_rgba(60,30,52,0.35)] transition-opacity duration-300"
            style={{ opacity: ready ? 0 : 1, transitionDelay: swap }}
          />
        </div>
        {cake && (
          <div className="absolute inset-0 transition-opacity duration-[900ms]" style={{ opacity: ready ? 1 : 0 }}>
            <HeroScene cake={cake} active={visible} onReady={onReady} onLost={onLost} onFail={onFail} mobile={mobile} />
          </div>
        )}
      </div>
      {/* Ladestand der 3D-Torte: feine Linie unter dem Bogen, verschwindet, sobald die Torte steht */}
      <div
        aria-hidden
        className="pointer-events-none absolute -bottom-9 left-1/2 z-[19] w-[46%] -translate-x-1/2 text-center transition-opacity duration-700"
        style={{ opacity: load !== null && !ready ? 1 : 0 }}
      >
        <div className="h-px w-full bg-rose/25">
          <div className="h-full origin-left bg-rose transition-transform duration-300 ease-out" style={{ transform: `scaleX(${load ?? 0})` }} />
        </div>
        <p className="mt-2 text-[0.62rem] uppercase tracking-[0.34em] text-cocoa/70">Torte wird gebacken · {Math.round((load ?? 0) * 100)} %</p>
      </div>
      {/* feine Innenkante des Rahmens, liegt über Vorhang und Torte */}
      <div aria-hidden className="stage-inset fade-in" style={{ "--d": "0.1s" } as React.CSSProperties} />
      {children}
    </div>
  );
}
