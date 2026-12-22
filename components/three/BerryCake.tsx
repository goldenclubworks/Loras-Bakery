"use client";

import * as THREE from "three";
import { useEffect, useMemo, useRef } from "react";
import { useFrame, useThree } from "@react-three/fiber";
import { drag, pointer } from "@/lib/pointer";
import { createCake, type CakeDrawing, type GrownCake } from "./cake/berry-cake";
import { makePlateGeometry, makePlateMaterial, PLATE_SCALE, CAKE_R, CM } from "./gen/kit";

/** Größe und Höhe der Torte samt Teller auf der Bühne */
const FIT = 1.32;
const HALF_H = 0.525 * FIT;
const PLATE_Y = -0.4715;
const PLATE_TOP = PLATE_Y + 0.055 * PLATE_SCALE;
/** Ruhiges Eigendrehen in rad/s (eine Umdrehung in gut zwei Minuten) und Obergrenze für den Schwung nach dem Ziehen */
const IDLE_SPIN = 0.05;
const MAX_FLING = 1.2;
/** Schokoladenseite: so steht die Torte auf dem Platzhalterfoto und beim ersten Bild */
const START_YAW = 0.8;

/** Ausschnitt der Bühne, in dem die Torte gezeichnet wird (Anteile von links und oben): spart Bildpunkte, in denen nie Torte ist */
export const CAKE_RECT = { x: 0.055, y: 0.3, w: 0.89, h: 0.52 };

type Vec = [number, number, number];

export type CakeEvents = {
  /** das erste Bild steht (auch nach verlorenem und wieder gefülltem Grafikspeicher) */
  onReady: () => void;
  /** das Betriebssystem hat den Grafikspeicher zurückgeholt */
  onLost: () => void;
  /** dieses Gerät kann die Torte nicht zeichnen */
  onFail: () => void;
};

/**
 * Die Beerentorte im Hero. Sie zeichnet sich mit eigenem, kleinem Renderer (cake/berry-cake.js) in eine durchsichtige Leinwand,
 * die genau über der Bühne liegt; Teller, Vorhang und Kamera gehören zur three.js-Szene. Beide werden im selben Bild gezeichnet.
 */
export default function BerryCake({ cake, slot, onRun, onReady, onLost, onFail }: CakeEvents & { cake: GrownCake; slot: React.RefObject<HTMLDivElement | null>; onRun: (run: boolean) => void }) {
  const { gl, camera, scene, advance } = useThree();
  const root = useRef<THREE.Group>(null);
  const space = useRef<THREE.Group>(null);
  const drawing = useRef<CakeDrawing | null>(null);
  /** das erste Bild ist fertig gezeichnet */
  const shown = useRef(false);
  const awake = useRef(false);
  const yaw = useRef(START_YAW);
  const spinVel = useRef(0);
  const plate = useMemo(() => ({ geo: makePlateGeometry(), mat: makePlateMaterial() }), []);
  const tmp = useMemo(() => ({ m: new THREE.Matrix4(), v: new THREE.Vector3() }), []);

  useEffect(
    () => () => {
      plate.geo.dispose();
      plate.mat.dispose();
    },
    [plate],
  );

  // Vorhang und Teller kompilieren und die Torte auf die Grafikkarte legen. Die Bühne steht dabei still, damit sie die Grafik nicht
  // aufhält; ebenso, wenn das Betriebssystem den Grafikspeicher zurückgeholt hat und er neu gefüllt wird.
  useEffect(() => {
    const host = slot.current;
    if (!host) return;
    const canvas = document.createElement("canvas");
    canvas.style.cssText = "position:absolute;inset:0;width:100%;height:100%;display:block";
    host.append(canvas);
    let gone = false;
    let made: CakeDrawing | undefined;
    // Ein Bild zeichnen und abwarten, bis es steht; erst dann läuft die Bühne an und löst das Foto ab
    const present = async (d: CakeDrawing) => {
      advance(0);
      await d.settled(gl.getContext() as WebGL2RenderingContext);
      if (gone) return;
      shown.current = true;
      onRun(true);
    };
    const lost = () => {
      awake.current = false;
      shown.current = false;
      onRun(false);
      onLost();
    };
    const back = () => {
      if (!gone && made) void present(made);
    };
    Promise.all([createCake(canvas, cake, { bright: 3.2, front: [-0.45, 0.5, 0.75, 0.26], onLost: lost, onBack: back }), gl.compileAsync(scene, camera).catch(() => undefined)])
      .then(([d]) => {
        made = d;
        if (gone) return d.dispose();
        drawing.current = d;
        return present(d);
      })
      .catch(() => {
        if (!gone) onFail();
      });
    return () => {
      gone = true;
      drawing.current = null;
      awake.current = false;
      shown.current = false;
      made?.dispose();
      canvas.remove();
    };
  }, [cake, slot, gl, camera, scene, advance, onRun, onLost, onFail]);

  useFrame((_, rawDt) => {
    const g = root.current;
    if (!g) return;
    const dt = Math.min(rawDt, 0.05);
    if (drag.dragging) {
      yaw.current += drag.yaw;
      spinVel.current = THREE.MathUtils.clamp(drag.yaw / Math.max(dt, 0.001), -MAX_FLING, MAX_FLING);
      drag.yaw = 0;
    } else if (awake.current) {
      // läuft aus dem Stand sanft an: die Torte vom Foto beginnt sich zu drehen
      spinVel.current = THREE.MathUtils.damp(spinVel.current, IDLE_SPIN, 1.6, dt);
      yaw.current += spinVel.current * dt;
    }
    g.rotation.y = yaw.current + pointer.x * 0.08;
  });

  /** Wird aufgerufen, wenn der Teller gezeichnet ist: Kamera und Lage stimmen dann auf das Bild genau mit der Szene überein. */
  const draw = (_r: THREE.WebGLRenderer, _s: THREE.Scene, cam: THREE.Camera) => {
    const d = drawing.current;
    const frame = space.current;
    if (!d || !frame) return;
    const back = tmp.m.copy(frame.matrixWorld).invert();
    const eye = tmp.v.setFromMatrixPosition(cam.matrixWorld).applyMatrix4(back).toArray() as Vec;
    const axis = (i: number, sign = 1) => tmp.v.setFromMatrixColumn(cam.matrixWorld, i).multiplyScalar(sign).transformDirection(back).toArray() as Vec;
    const f = axis(2, -1);
    const { x, y, w, h } = CAKE_RECT;
    const drawn = d.frame({
      eye,
      r: axis(0),
      u: axis(1),
      f,
      tan: Math.tan(THREE.MathUtils.degToRad((cam as THREE.PerspectiveCamera).fov) / 2) * h,
      shift: [(1 - 2 * x - w) / w, (2 * y + h - 1) / h],
      focus: -(eye[0] * f[0] + eye[1] * f[1] + eye[2] * f[2]) - 5,
    });
    if (drawn && shown.current && !awake.current) {
      awake.current = true;
      onReady();
    }
  };

  return (
    <group ref={root} scale={FIT} position={[0, HALF_H, 0]} rotation={[0, START_YAW, 0]}>
      <mesh geometry={plate.geo} material={plate.mat} position={[0, PLATE_Y, 0]} scale={PLATE_SCALE} castShadow onAfterRender={draw} />
      {/* unsichtbarer Tortenkörper: wirft den Schatten der Torte auf den Vorhang */}
      <mesh position={[0, PLATE_TOP + 4 * CM, 0]} castShadow>
        <cylinderGeometry args={[CAKE_R * CM, CAKE_R * CM, 8 * CM, 48]} />
        <meshBasicMaterial colorWrite={false} depthWrite={false} />
      </mesh>
      {/* Raum der Torte: Zentimeter, z nach oben, Fuß bei −6 auf dem Teller */}
      <group ref={space} position={[0, PLATE_TOP + 6 * CM, 0]} rotation={[-Math.PI / 2, 0, 0]} scale={CM} />
    </group>
  );
}
