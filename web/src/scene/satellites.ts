import {
  BufferAttribute, BufferGeometry, Color, DynamicDrawUsage, InterleavedBuffer, InterleavedBufferAttribute, Points,
  ShaderMaterial, Vector3,
} from 'three';
import { hermiteWeights, type Weights } from './hermite';
import type { KeyframePair } from './keyframes';

const STRIDE = 6; // x y z vx vy vz

const vertexShader = /* glsl */ `
  // Position and velocity at the keyframes before and after now. The graphics
  // card does the interpolation, so moving every satellite costs the CPU nothing.
  attribute vec3 velocity;
  attribute vec3 endPosition;
  attribute vec3 endVelocity;
  attribute vec3 tint;
  attribute float shown;
  // 1 for debris, which exists only after a break-up. -1 for a satellite that
  // it destroyed, which exists only before. 0 for everything else.
  attribute float fate;
  uniform bool brokenUp;
  uniform float backgroundLight;
  uniform vec4 weights;
  uniform vec3 sun;
  uniform float pixelRatio;
  varying vec3 vColor;

  const float EARTH_RADIUS = 6378.137;

  void main() {
    // The engine reports zero for objects whose orbit it cannot predict.
    bool known = dot(position, position) > 1.0 && dot(endPosition, endPosition) > 1.0;
    bool exists = fate == 0.0 || (fate > 0.0) == brokenUp;
    if (!known || !exists || shown < 0.5) {
      gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
      gl_PointSize = 0.0;
      return;
    }
    vec3 r = position * weights.x + velocity * weights.y + endPosition * weights.z + endVelocity * weights.w;

    // Dim satellites that are in the Earth's shadow.
    float along = dot(r, sun);
    float across = length(r - sun * along);
    float lit = along < 0.0 ? smoothstep(EARTH_RADIUS - 60.0, EARTH_RADIUS + 60.0, across) : 1.0;
    vColor = tint * mix(0.5, 1.0, lit) * (fate == 0.0 ? backgroundLight : 1.0);

    vec4 view = modelViewMatrix * vec4(r, 1.0);
    gl_Position = projectionMatrix * view;
    gl_PointSize = pixelRatio * clamp(7.0 / -view.z, 1.7, 7.0);
  }
`;

const fragmentShader = /* glsl */ `
  varying vec3 vColor;
  void main() {
    float d = length(gl_PointCoord - 0.5);
    float alpha = 1.0 - smoothstep(0.36, 0.5, d);
    if (alpha < 0.05) discard;
    gl_FragColor = vec4(vColor, alpha);
    #include <colorspace_fragment>
  }
`;

/** The most debris that can be drawn, which is also the engine's limit. */
const MAX_DEBRIS = 5000;
const DIMMED = 0.45;

export interface DrawnBreakup {
  time: number;
  destroyed: readonly number[];
  pieces: number;
  colorOf: (piece: number) => string;
}

interface Slot {
  time: number;
  buffer: InterleavedBuffer;
}

/** Every satellite, and any simulated debris, drawn as one set of points in TEME kilometres. */
export class SatelliteCloud {
  readonly points: Points<BufferGeometry, ShaderMaterial>;
  private start: Slot;
  private end: Slot;
  private weights: Weights = [1, 0, 0, 0];
  private readonly tint: BufferAttribute;
  private readonly shown: BufferAttribute;
  private readonly fate: BufferAttribute;
  private breakupTime = Infinity;
  private pieces = 0;

  constructor(private readonly catalogSize: number, colorOf: (index: number) => string) {
    const capacity = catalogSize + MAX_DEBRIS;
    const slot = (): Slot => {
      const buffer = new InterleavedBuffer(new Float32Array(capacity * STRIDE), STRIDE);
      buffer.setUsage(DynamicDrawUsage);
      return { time: NaN, buffer };
    };
    this.start = slot();
    this.end = slot();

    this.tint = new BufferAttribute(new Float32Array(capacity * 3), 3);
    this.shown = new BufferAttribute(new Float32Array(capacity).fill(1), 1);
    this.fate = new BufferAttribute(new Float32Array(capacity), 1);
    this.paint(0, catalogSize, colorOf);

    const geometry = new BufferGeometry();
    geometry.setAttribute('tint', this.tint);
    geometry.setAttribute('shown', this.shown);
    geometry.setAttribute('fate', this.fate);
    geometry.setDrawRange(0, catalogSize);
    const material = new ShaderMaterial({
      vertexShader,
      fragmentShader,
      transparent: true,
      depthWrite: false,
      uniforms: {
        weights: { value: this.weights },
        sun: { value: new Vector3(1, 0, 0) },
        pixelRatio: { value: 1 },
        brokenUp: { value: false },
        backgroundLight: { value: 1 },
      },
    });
    this.points = new Points(geometry, material);
    this.points.frustumCulled = false; // positions are only known to the shader
    this.bindSlots();
  }

  /** How many points there are, debris included. */
  get size(): number {
    return this.catalogSize + this.pieces;
  }

  /** Shows a break-up, or goes back to the real satellites only. */
  setBreakup(breakup: DrawnBreakup | undefined): void {
    this.breakupTime = breakup?.time ?? Infinity;
    this.pieces = Math.min(MAX_DEBRIS, breakup?.pieces ?? 0);
    this.fate.array.fill(0);
    for (const i of breakup?.destroyed ?? []) this.fate.setX(i, -1);
    for (let i = this.catalogSize; i < this.size; i++) this.fate.setX(i, 1);
    this.fate.needsUpdate = true;
    if (breakup) this.paint(this.catalogSize, this.size, (i) => breakup.colorOf(i - this.catalogSize));
    this.points.geometry.setDrawRange(0, this.size);
    this.points.material.uniforms.backgroundLight.value = breakup ? DIMMED : 1;
    // The keyframes held now have the wrong debris in them.
    for (const slot of [this.start, this.end]) {
      slot.time = NaN;
      slot.buffer.array.fill(0, this.catalogSize * STRIDE);
      slot.buffer.needsUpdate = true;
    }
  }

  private paint(from: number, to: number, colorOf: (index: number) => string): void {
    const color = new Color();
    for (let i = from; i < to; i++) color.set(colorOf(i)).toArray(this.tint.array, i * 3);
    this.tint.needsUpdate = true;
  }

  setKeyframes({ start, end }: KeyframePair): void {
    if (this.start.time === start.time && this.end.time === end.time) return;
    // Usually the old end is the new start, so only one side is uploaded.
    if (this.end.time === start.time) [this.start, this.end] = [this.end, this.start];
    for (const [slot, frame] of [[this.start, start], [this.end, end]] as const) {
      if (slot.time === frame.time) continue;
      slot.buffer.array.set(frame.states);
      slot.buffer.needsUpdate = true;
      slot.time = frame.time;
    }
    this.bindSlots();
  }

  setTime(time: number): void {
    this.points.material.uniforms.brokenUp.value = time >= this.breakupTime;
    const spacing = this.end.time - this.start.time;
    if (!(spacing > 0)) return;
    // While new keyframes are on their way, hold still at the edge of the old
    // ones instead of flying off along the cubic.
    const s = Math.min(1, Math.max(0, (time - this.start.time) / spacing));
    this.weights = hermiteWeights(s, spacing);
    this.points.material.uniforms.weights.value = this.weights;
  }

  covers(time: number): boolean {
    return this.start.time <= time && time <= this.end.time;
  }

  setSun(direction: Vector3): void {
    this.points.material.uniforms.sun.value.copy(direction);
  }

  setPixelRatio(ratio: number): void {
    this.points.material.uniforms.pixelRatio.value = ratio;
  }

  setShown(isShown: (index: number) => boolean): void {
    for (let i = 0; i < this.catalogSize; i++) this.shown.setX(i, isShown(i) ? 1 : 0);
    this.shown.needsUpdate = true;
  }

  isShown(index: number): boolean {
    const fate = this.fate.getX(index);
    const exists = fate === 0 || fate > 0 === this.points.material.uniforms.brokenUp.value;
    return exists && this.shown.getX(index) > 0.5;
  }

  /** Where an object is drawn now, in TEME km. False if it is not known. */
  positionOf(index: number, out: Vector3): boolean {
    const a = this.start.buffer.array;
    const b = this.end.buffer.array;
    const k = index * STRIDE;
    const [p0, v0, p1, v1] = this.weights;
    const at = (axis: number): number =>
      a[k + axis] * p0 + a[k + 3 + axis] * v0 + b[k + axis] * p1 + b[k + 3 + axis] * v1;
    out.set(at(0), at(1), at(2));
    const known = (array: ArrayLike<number>): boolean => array[k] !== 0 || array[k + 1] !== 0 || array[k + 2] !== 0;
    return known(a) && known(b);
  }

  private bindSlots(): void {
    const { geometry } = this.points;
    geometry.setAttribute('position', new InterleavedBufferAttribute(this.start.buffer, 3, 0));
    geometry.setAttribute('velocity', new InterleavedBufferAttribute(this.start.buffer, 3, 3));
    geometry.setAttribute('endPosition', new InterleavedBufferAttribute(this.end.buffer, 3, 0));
    geometry.setAttribute('endVelocity', new InterleavedBufferAttribute(this.end.buffer, 3, 3));
  }
}
