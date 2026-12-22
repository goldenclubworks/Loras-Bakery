"use client";

import * as THREE from "three";
import { useEffect, useRef, useState } from "react";
import { Canvas, useFrame } from "@react-three/fiber";
import { Environment, Lightformer, PerformanceMonitor } from "@react-three/drei";
import BerryCake, { CAKE_RECT, type CakeEvents } from "./BerryCake";
import type { GrownCake } from "./cake/berry-cake";
import Curtain from "./Curtain";
import { CANVAS_W } from "./stage";
import { pointer } from "@/lib/pointer";

const damp = THREE.MathUtils.damp;
const pct = (v: number) => `${v * 100}%`;

/**
 * Maße der Bühne. Die Leinwand ist so groß wie der Bogen plus Überstand (oben 2 %, unten 14 %, Breite 106 %), die Welt wird
 * so gelegt, dass 1 Bogenbreite = U Einheiten. So sitzt der gerenderte Vorhang deckungsgleich im Bogen der Seite.
 */
const VIEW_W = 6.55; // sichtbare Breite bei z = 0
const U = VIEW_W / CANVAS_W; // Welteinheiten pro Bogenbreite
const Y_BOTTOM = -0.5867 * U; // Unterkante des Bogens
const Y_TOP = 0.7467 * U; // Scheitel des Bogens
const DIST = 14;
const CURTAIN_Z = -2.8;
const K = (DIST - CURTAIN_Z) / DIST; // Perspektiv-Ausgleich für die Tiefe des Vorhangs
const CAKE_Y = -0.6; // Torte samt Teller steht ganz im Bogen (im weißen Rahmen), nichts ragt über den Bogenfuß hinaus
const CAKE_SCALE = 2.0; // die Torte füllt rund 80 % der Bogenbreite
const TILT = 0.5; // Blick von schräg oben auf die Torte

type Props = CakeEvents & { cake: GrownCake; mobile: boolean };

function Stage({ mobile, ...cake }: Props & { slot: React.RefObject<HTMLDivElement | null>; onRun: (run: boolean) => void }) {
  const tilt = useRef<THREE.Group>(null);
  const aspectRef = useRef(0);

  useEffect(() => {
    const onMove = (e: PointerEvent) => {
      // Finger (Scrollen, Ziehen) soll die Bühne nicht mitkippen: Parallaxe nur für Maus und Stift
      if (e.pointerType === "touch") return;
      pointer.x = (e.clientX / window.innerWidth) * 2 - 1;
      pointer.y = (e.clientY / window.innerHeight) * 2 - 1;
    };
    window.addEventListener("pointermove", onMove, { passive: true });
    return () => window.removeEventListener("pointermove", onMove);
  }, []);

  useFrame((state, rawDt) => {
    const tl = tilt.current;
    if (!tl) return;
    const dt = Math.min(rawDt, 0.25);
    tl.rotation.x = damp(tl.rotation.x, TILT + pointer.y * 0.07, 4, dt);
    tl.rotation.z = damp(tl.rotation.z, -pointer.x * 0.045, 4, dt);
    // leichte Kamera-Parallaxe: der Vorhang liegt weiter hinten und wandert dadurch minimal gegen die Torte
    const cam = state.camera as THREE.PerspectiveCamera;
    // feste sichtbare Breite, egal wie das Seitenverhältnis der Leinwand gerade ist
    const aspect = state.size.width / Math.max(state.size.height, 1);
    if (Math.abs(aspect - aspectRef.current) > 0.001) {
      aspectRef.current = aspect;
      cam.fov = THREE.MathUtils.radToDeg(2 * Math.atan(VIEW_W / aspect / 2 / DIST));
      cam.updateProjectionMatrix();
    }
    cam.position.x = damp(cam.position.x, pointer.x * 0.22, 3, dt);
    cam.position.y = damp(cam.position.y, -pointer.y * 0.12, 3, dt);
    cam.lookAt(0, 0, 0);
  });

  // etwas größer als der Bogen, damit hinter dem „Fenster“ immer Stoff hängt
  const curtainW = U * K * 1.16;
  const curtainH = (Y_TOP - Y_BOTTOM) * K * 1.12;
  const curtainCy = ((Y_TOP + Y_BOTTOM) / 2) * K;

  return (
    <>
      <group position={[0, curtainCy, CURTAIN_Z]}>
        <Curtain width={curtainW} height={curtainH} segments={mobile ? [90, 120] : [128, 168]} />
      </group>
      <group scale={CAKE_SCALE} position={[0, CAKE_Y, 0]}>
        <directionalLight
          castShadow
          position={[3.4, 4.6, 3.8]}
          intensity={2.6}
          color="#fff1dd"
          shadow-mapSize={[1536, 1536]}
          shadow-camera-near={1}
          shadow-camera-far={20}
          shadow-camera-left={-5}
          shadow-camera-right={5}
          shadow-camera-top={5}
          shadow-camera-bottom={-5}
          shadow-bias={-0.0006}
          shadow-normalBias={0.03}
          shadow-radius={4}
        />
        <directionalLight position={[-4, 3, -2.5]} intensity={1.3} color="#ffe9d0" />
        <group ref={tilt} rotation={[TILT, 0, 0]}>
          <group position={[0, -0.5, 0]}>
            <BerryCake {...cake} />
          </group>
        </group>
      </group>
    </>
  );
}

/** Eigenständiges Canvas im Hero: rendert nur, solange `active` gilt (Hero sichtbar, Tab im Vordergrund). */
export default function HeroScene({ active, ...stage }: Props & { active: boolean }) {
  // Auflösung passt sich der Grafikleistung an: bei schwachen Geräten fällt die Pixeldichte auf 1
  const [dpr, setDpr] = useState<[number, number]>([1, 1.5]);
  const slot = useRef<HTMLDivElement>(null);
  // Die Bühne läuft nur, solange die Torte fertig auf der Grafikkarte liegt: sonst würde der noch unsichtbare Vorhang sie aufhalten
  const [run, setRun] = useState(false);
  return (
    <>
      <Canvas
        shadows
        frameloop={active && run ? "always" : "never"}
        dpr={dpr}
        camera={{ fov: 36, position: [0, 0, DIST], near: 0.5, far: 60 }}
        gl={{ antialias: true, alpha: true, powerPreference: "high-performance" }}
        onCreated={({ gl }) => {
          gl.toneMapping = THREE.NeutralToneMapping;
          gl.toneMappingExposure = 1.05;
          gl.shadowMap.type = THREE.PCFShadowMap;
        }}
        style={{ position: "absolute", inset: 0, pointerEvents: "none" }}
        aria-hidden
      >
        <PerformanceMonitor onDecline={() => setDpr([0.85, 1])} flipflops={2} />
        <hemisphereLight args={["#fff4e4", "#d9bfa8", 0.55]} />
        <Environment resolution={512} frames={1}>
          {/* Studio wie auf einem Foto: große Softbox oben links, zwei lange Streifenlichter (ziehen sich als Glanzlinien über Schokolade und Früchte), warmes Gegenlicht, helle Platte als Bounce von unten */}
          <Lightformer form="rect" intensity={4.6} color="#fff1e0" position={[-5, 6, 5]} scale={[8, 6, 1]} onUpdate={(s) => s.lookAt(0, 0, 0)} />
          <Lightformer form="rect" intensity={7} color="#fff6ea" position={[-8, 1.5, 3]} scale={[1.1, 9, 1]} onUpdate={(s) => s.lookAt(0, 0, 0)} />
          <Lightformer form="rect" intensity={4} color="#eaf0ff" position={[8, 2, 2]} scale={[1.4, 8, 1]} onUpdate={(s) => s.lookAt(0, 0, 0)} />
          <Lightformer form="rect" intensity={5} color="#ffe2c4" position={[0, 4, -8]} scale={[11, 2.2, 1]} onUpdate={(s) => s.lookAt(0, 0, 0)} />
          <Lightformer form="rect" intensity={2.4} color="#ffd8c4" position={[0, -3, 6]} scale={[10, 2, 1]} onUpdate={(s) => s.lookAt(0, 0, 0)} />
          <Lightformer form="rect" intensity={1.8} color="#fff8ee" position={[0, 9, 0]} scale={[10, 10, 1]} onUpdate={(s) => s.lookAt(0, 0, 0)} />
        </Environment>
        <Stage {...stage} slot={slot} onRun={setRun} />
      </Canvas>
      {/* Leinwand der Torte, liegt über Vorhang und Teller */}
      <div ref={slot} aria-hidden className="pointer-events-none absolute" style={{ left: pct(CAKE_RECT.x), top: pct(CAKE_RECT.y), width: pct(CAKE_RECT.w), height: pct(CAKE_RECT.h) }} />
    </>
  );
}
