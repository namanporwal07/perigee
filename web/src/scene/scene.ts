import {
  BufferAttribute, BufferGeometry, Group, LineBasicMaterial, LineLoop, Mesh, MeshBasicMaterial, PerspectiveCamera, Points,
  PointsMaterial, Scene, SphereGeometry, Vector3, WebGLRenderer,
} from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { Line2 } from 'three/addons/lines/Line2.js';
import { LineGeometry } from 'three/addons/lines/LineGeometry.js';
import { LineMaterial } from 'three/addons/lines/LineMaterial.js';
import type { BreakupPlan, Engine, Site } from '../engine/engine';
import { Earth } from './earth';
import type { Keyframes } from './keyframes';
import { type DrawnBreakup, SatelliteCloud } from './satellites';

export const EARTH_RADIUS_KM = 6378.137;
const HOME_DISTANCE = 3.6;
const NORTH = new Vector3(0, 1, 0);
const ENCOUNTER_DISTANCE = 0.05;
const BREAKUP_DISTANCE = 0.45;
const FOOTPRINT_POINTS = 128;

export interface ScreenPoint {
  x: number;
  y: number;
  visible: boolean;
}

interface OrbitLine {
  index: number;
  line: Line2;
  /** Middle of the time span that the line was drawn for. */
  time: number;
  halfPeriod: number;
}

/**
 * The 3D view. One scene unit is one Earth radius. The engine's axes have z
 * towards the north pole and three.js has y up, so everything that uses engine
 * coordinates sits in `space`, which is scaled and tipped over to match.
 */
export class GlobeScene {
  readonly cloud: SatelliteCloud;
  private readonly renderer: WebGLRenderer;
  private readonly scene = new Scene();
  private readonly camera = new PerspectiveCamera(38, 1, 0.01, 200);
  private controls: OrbitControls;
  private readonly space = new Group();
  private readonly footprint: LineLoop<BufferGeometry, LineBasicMaterial>;
  private orbits: OrbitLine[] = [];
  private following: number | undefined;
  private readonly sitePin: Mesh;
  private readonly scratch = new Vector3();

  private constructor(
    private readonly canvas: HTMLCanvasElement,
    renderer: WebGLRenderer,
    private readonly earth: Earth,
    private readonly engine: Engine,
    private readonly keyframes: Keyframes,
    colorOf: (index: number) => string,
  ) {
    this.renderer = renderer;
    this.cloud = new SatelliteCloud(engine.size, colorOf);
    this.space.rotation.x = -Math.PI / 2;
    this.space.scale.setScalar(1 / EARTH_RADIUS_KM);

    this.footprint = new LineLoop(
      new BufferGeometry().setAttribute('position', new BufferAttribute(new Float32Array(FOOTPRINT_POINTS * 3), 3)),
      new LineBasicMaterial({ color: '#ffffff', transparent: true, opacity: 0.4 }),
    );
    this.footprint.frustumCulled = false;
    this.footprint.visible = false;

    this.sitePin = new Mesh(new SphereGeometry(0.007, 16, 12), new MeshBasicMaterial({ color: '#ffd9a0' }));
    earth.attach(this.sitePin);

    this.space.add(this.cloud.points, this.footprint);
    this.scene.add(earth.group, this.space, makeStars());
    this.space.updateMatrixWorld();

    this.camera.position.set(0, 1.2, 1).setLength(HOME_DISTANCE);
    this.controls = this.makeControls(new Vector3(), NORTH);

    new ResizeObserver(() => this.resize()).observe(canvas);
    this.resize();
  }

  static async create(
    canvas: HTMLCanvasElement,
    engine: Engine,
    keyframes: Keyframes,
    colorOf: (index: number) => string,
  ): Promise<GlobeScene> {
    const renderer = new WebGLRenderer({ canvas, antialias: true });
    const earth = await Earth.load(Math.min(8, renderer.capabilities.getMaxAnisotropy()));
    return new GlobeScene(canvas, renderer, earth, engine, keyframes, colorOf);
  }

  render(time: number, rate: number): void {
    const pair = this.keyframes.around(time, rate);
    if (pair) this.cloud.setKeyframes(pair);
    this.cloud.setTime(time);

    const sun = new Vector3(...this.engine.sunDirection(time));
    this.cloud.setSun(sun);
    this.earth.update(this.engine.greenwichAngle(time), new Vector3(sun.x, sun.z, -sun.y));

    this.refreshOrbits(time);
    this.updateFootprint();
    this.moveCamera();
    this.sitePin.visible = !this.isFollowing; // enormous from close by
    this.renderer.render(this.scene, this.camera);
  }

  /** Whether the keyframes on screen cover this time. */
  hasDrawn(time: number): boolean {
    return this.cloud.covers(time);
  }

  /** Adds a simulated break-up, or takes it away. */
  setBreakup(plan: BreakupPlan | null, drawn?: DrawnBreakup): void {
    this.keyframes.setBreakup(plan);
    this.cloud.setBreakup(drawn);
  }

  /** Draws the orbits of these objects, and the footprint if there is only one. */
  setSelection(indices: readonly number[], time: number): void {
    for (const { line } of this.orbits) {
      this.space.remove(line);
      line.geometry.dispose();
      line.material.dispose();
    }
    this.orbits = indices.map((index, order) => {
      const material = new LineMaterial({
        color: order === 0 ? '#ffffff' : '#f2b8a0', linewidth: 1.6, transparent: true, opacity: 0.8,
      });
      const line = new Line2(new LineGeometry(), material);
      line.frustumCulled = false;
      this.space.add(line);
      return { index, line, time: NaN, halfPeriod: 0 };
    });
    this.refreshOrbits(time);
  }

  /** Keeps the camera on an object, seen from above and to one side. */
  follow(index: number): void {
    const target = this.scenePosition(index, new Vector3());
    if (!target) return;
    const away = this.camera.position.clone().sub(this.controls.target).normalize();
    this.lookFrom(index, target, away.addScaledVector(target.clone().normalize(), 1.2), 0.8);
  }

  /**
   * Follows `index` from close by, side-on to the line between it and `other`,
   * so that the other object can be seen coming in with the horizon behind.
   */
  followEncounter(index: number, other: number): void {
    const target = this.scenePosition(index, new Vector3());
    const partner = this.scenePosition(other, new Vector3());
    if (!target || !partner) return;
    this.lookFromSide(index, target, partner.sub(target), 0.35, ENCOUNTER_DISTANCE);
  }

  /** Follows an object from far enough away to see debris spread out from it. */
  followBreakup(index: number): void {
    const target = this.scenePosition(index, new Vector3());
    if (target) this.lookFromSide(index, target, NORTH, 0.5, BREAKUP_DISTANCE);
  }

  /** Looks at right angles to `along`, with the Earth below and a bit behind. */
  private lookFromSide(index: number, target: Vector3, along: Vector3, height: number, distance: number): void {
    const up = target.clone().normalize();
    const side = up.clone().cross(along);
    if (side.lengthSq() < 1e-12) side.set(1, 0, 0); // directly above
    this.lookFrom(index, target, side.normalize().addScaledVector(up, height), distance);
  }

  /** Goes back to looking at the whole Earth. */
  stopFollowing(): void {
    if (!this.isFollowing) return;
    this.following = undefined;
    this.camera.position.setLength(HOME_DISTANCE);
    this.controls = this.makeControls(new Vector3(), NORTH);
  }

  get isFollowing(): boolean {
    return this.following !== undefined;
  }

  private lookFrom(index: number, target: Vector3, direction: Vector3, distance: number): void {
    this.following = index;
    this.camera.position.copy(target).addScaledVector(direction.normalize(), distance);
    this.controls = this.makeControls(target, target.clone().normalize());
  }

  /**
   * OrbitControls fixes which way is up when it is created. Close to a
   * satellite that should be away from the ground below, not towards the north
   * pole, so changing between the two needs new controls.
   */
  private makeControls(target: Vector3, up: Vector3): OrbitControls {
    this.controls?.dispose();
    this.camera.up.copy(up);
    const controls = new OrbitControls(this.camera, this.canvas);
    controls.target.copy(target);
    controls.enableDamping = true;
    controls.dampingFactor = 0.08;
    controls.enablePan = false;
    controls.zoomSpeed = 0.7;
    controls.minDistance = this.isFollowing ? 0.004 : 1.12;
    controls.maxDistance = this.isFollowing ? 12 : 40;
    return controls;
  }

  /** Turns the globe so that an object, or a place on the ground, faces us. */
  faceObject(index: number): void {
    const p = this.scenePosition(index, new Vector3());
    if (p) this.face(p);
  }

  faceSite(site: Site, time: number): void {
    this.earth.update(this.engine.greenwichAngle(time), new Vector3(1, 0, 0));
    this.face(this.earth.groundToScene(siteVector(site)));
  }

  setSite(site: Site): void {
    this.sitePin.position.copy(siteVector(site));
  }

  zoom(factor: number): void {
    const { target } = this.controls;
    const offset = this.camera.position.clone().sub(target);
    const length = Math.min(this.controls.maxDistance, Math.max(this.controls.minDistance, offset.length() * factor));
    this.camera.position.copy(target).add(offset.setLength(length));
  }

  /** Where an object appears on the canvas, in CSS pixels. */
  project(index: number): ScreenPoint | undefined {
    const p = this.scenePosition(index, this.scratch);
    if (!p) return undefined;
    const visible = !this.behindEarth(p);
    p.project(this.camera);
    const { clientWidth: w, clientHeight: h } = this.canvas;
    return { x: (p.x + 1) * 0.5 * w, y: (1 - p.y) * 0.5 * h, visible: visible && p.z < 1 };
  }

  /** The object nearest to a point on the canvas, within `radius` pixels. */
  pick(x: number, y: number, radius: number): number | undefined {
    let best: number | undefined;
    let bestDistance = radius;
    for (let i = 0; i < this.cloud.size; i++) {
      if (!this.cloud.isShown(i)) continue;
      const p = this.project(i);
      if (!p?.visible) continue;
      const d = Math.hypot(p.x - x, p.y - y);
      if (d < bestDistance) {
        bestDistance = d;
        best = i;
      }
    }
    return best;
  }

  private scenePosition(index: number, out: Vector3): Vector3 | undefined {
    return this.cloud.positionOf(index, out) ? out.applyMatrix4(this.space.matrixWorld) : undefined;
  }

  private behindEarth(p: Vector3): boolean {
    // Does the line from the camera to the object cross the unit sphere?
    const eye = this.camera.position;
    const dx = p.x - eye.x, dy = p.y - eye.y, dz = p.z - eye.z;
    const length = Math.hypot(dx, dy, dz);
    const along = -(eye.x * dx + eye.y * dy + eye.z * dz) / length;
    if (along <= 0 || along >= length) return false;
    return eye.lengthSq() - along * along < 0.99;
  }

  private face(point: Vector3): void {
    if (this.isFollowing) return;
    const distance = this.camera.position.length();
    const direction = point.clone().normalize();
    // Keep off the poles, where the controls would flip over.
    direction.y = Math.min(0.9, Math.max(-0.9, direction.y));
    this.camera.position.copy(direction.setLength(distance));
  }

  private moveCamera(): void {
    const target = this.following === undefined ? undefined : this.scenePosition(this.following, new Vector3());
    if (target) {
      // Carry the camera along, so that the view of the object holds still.
      this.camera.position.add(this.scratch.copy(target).sub(this.controls.target));
      this.controls.target.copy(target);
    }
    this.controls.update();
    // Never end up underground.
    if (this.camera.position.length() < 1.02) this.camera.position.setLength(1.02);

    // A close near plane is needed when zoomed in, but it wastes depth
    // precision otherwise, so it moves with the camera.
    const toTarget = this.camera.position.distanceTo(this.controls.target);
    const toGround = this.camera.position.length() - 1;
    this.camera.near = Math.min(0.1, Math.max(1e-4, Math.min(toTarget, toGround) * 0.2));
    this.camera.updateProjectionMatrix();
  }

  private refreshOrbits(time: number): void {
    for (const orbit of this.orbits) {
      // Orbits drift slowly, so redraw every quarter turn.
      if (Math.abs(time - orbit.time) < orbit.halfPeriod / 2) continue;
      const path = this.engine.orbit(orbit.index, time, 361);
      orbit.time = time;
      orbit.halfPeriod = this.engine.objectPeriod(orbit.index) / 2;
      orbit.line.visible = path.length >= 6;
      if (!orbit.line.visible) continue;
      orbit.line.geometry.dispose();
      orbit.line.geometry = new LineGeometry().setPositions(path);
    }
  }

  /** The circle on the ground from which the object is above the horizon. */
  private updateFootprint(): void {
    const index = this.orbits.length === 1 ? this.orbits[0].index : undefined;
    this.footprint.visible = index !== undefined && this.cloud.isShown(index) && this.cloud.positionOf(index, this.scratch);
    if (!this.footprint.visible) return;
    const radius = this.scratch.length();
    const up = this.scratch.divideScalar(radius);
    const halfAngle = Math.acos(Math.min(1, EARTH_RADIUS_KM / radius));
    const east = new Vector3(0, 0, 1).cross(up).normalize();
    const north = up.clone().cross(east);
    const ground = EARTH_RADIUS_KM * 1.002;
    const positions = this.footprint.geometry.attributes.position;
    for (let i = 0; i < FOOTPRINT_POINTS; i++) {
      const a = (i / FOOTPRINT_POINTS) * 2 * Math.PI;
      const s = Math.sin(halfAngle) * ground;
      const c = Math.cos(halfAngle) * ground;
      const e = Math.cos(a) * s;
      const n = Math.sin(a) * s;
      positions.setXYZ(
        i, up.x * c + east.x * e + north.x * n, up.y * c + east.y * e + north.y * n, up.z * c + east.z * e + north.z * n,
      );
    }
    positions.needsUpdate = true;
  }

  private resize(): void {
    const { clientWidth: width, clientHeight: height } = this.canvas;
    if (width === 0 || height === 0) return;
    const ratio = Math.min(devicePixelRatio, 2);
    this.renderer.setPixelRatio(ratio);
    this.renderer.setSize(width, height, false);
    this.cloud.setPixelRatio(ratio);
    this.camera.aspect = width / height;
    // Widen the view on tall screens so that the whole globe still fits.
    this.camera.fov = width < height ? Math.min(70, 38 / this.camera.aspect) : 38;
    this.camera.updateProjectionMatrix();
  }
}

/** A site on the unit globe, in the globe's own axes. */
function siteVector({ latitude, longitude }: Site): Vector3 {
  const lat = (latitude * Math.PI) / 180;
  const lon = (longitude * Math.PI) / 180;
  return new Vector3(Math.cos(lat) * Math.cos(lon), Math.sin(lat), -Math.cos(lat) * Math.sin(lon));
}

/** Decoration only: these are not real star positions. */
function makeStars(): Points {
  const count = 1800;
  const positions = new Float32Array(count * 3);
  const p = new Vector3();
  for (let i = 0; i < count; i++) p.randomDirection().multiplyScalar(100).toArray(positions, i * 3);
  return new Points(
    new BufferGeometry().setAttribute('position', new BufferAttribute(positions, 3)),
    new PointsMaterial({ color: '#8d8f96', size: 1.3, sizeAttenuation: false }),
  );
}
