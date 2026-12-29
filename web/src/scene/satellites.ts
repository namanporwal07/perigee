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
  uniform vec4 weights;
  uniform vec3 sun;
  uniform float pixelRatio;
  varying vec3 vColor;

  const float EARTH_RADIUS = 6378.137;

  void main() {
    // The engine reports zero for objects whose orbit it cannot predict.
    bool known = dot(position, position) > 1.0 && dot(endPosition, endPosition) > 1.0;
    if (!known || shown < 0.5) {
      gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
      gl_PointSize = 0.0;
      return;
    }
    vec3 r = position * weights.x + velocity * weights.y + endPosition * weights.z + endVelocity * weights.w;

    // Dim satellites that are in the Earth's shadow.
    float along = dot(r, sun);
    float across = length(r - sun * along);
    float lit = along < 0.0 ? smoothstep(EARTH_RADIUS - 60.0, EARTH_RADIUS + 60.0, across) : 1.0;
    vColor = tint * mix(0.5, 1.0, lit);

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

interface Slot {
  time: number;
  buffer: InterleavedBuffer;
}

/** Every satellite, drawn as one set of points in TEME kilometres. */
export class SatelliteCloud {
  readonly points: Points<BufferGeometry, ShaderMaterial>;
  private start: Slot;
  private end: Slot;
  private weights: Weights = [1, 0, 0, 0];
  private readonly shown: BufferAttribute;

  constructor(private readonly count: number, colorOf: (index: number) => string) {
    const slot = (): Slot => {
      const buffer = new InterleavedBuffer(new Float32Array(count * STRIDE), STRIDE);
      buffer.setUsage(DynamicDrawUsage);
      return { time: NaN, buffer };
    };
    this.start = slot();
    this.end = slot();

    const tint = new Float32Array(count * 3);
    const color = new Color();
    for (let i = 0; i < count; i++) color.set(colorOf(i)).toArray(tint, i * 3);
    this.shown = new BufferAttribute(new Float32Array(count).fill(1), 1);

    const geometry = new BufferGeometry();
    geometry.setAttribute('tint', new BufferAttribute(tint, 3));
    geometry.setAttribute('shown', this.shown);
    const material = new ShaderMaterial({
      vertexShader,
      fragmentShader,
      transparent: true,
      depthWrite: false,
      uniforms: {
        weights: { value: this.weights },
        sun: { value: new Vector3(1, 0, 0) },
        pixelRatio: { value: 1 },
      },
    });
    this.points = new Points(geometry, material);
    this.points.frustumCulled = false; // positions are only known to the shader
    this.bindSlots();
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
    for (let i = 0; i < this.count; i++) this.shown.setX(i, isShown(i) ? 1 : 0);
    this.shown.needsUpdate = true;
  }

  isShown(index: number): boolean {
    return this.shown.getX(index) > 0.5;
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
