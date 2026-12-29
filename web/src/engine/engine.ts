import createModule, {
  type Conjunction,
  type Engine as WasmEngine,
  type MainModule,
  type ObjectState,
  type PassInfo,
} from '../wasm/perigee.mjs';

export type { Conjunction, ObjectState, PassInfo };

/** What the engine knows about one object. `index` is its place in the catalogue. */
export interface SpaceObject {
  index: number;
  name: string;
  designator: string;
  catalogNumber: number;
  epoch: number;
  inclination: number;
  eccentricity: number;
  perigeeKm: number;
  apogeeKm: number;
  periodMinutes: number;
}

export interface Site {
  latitude: number;
  longitude: number;
  altitudeM: number;
}

export type Vector = readonly [number, number, number];

/**
 * Typed wrapper round the WebAssembly engine. WebAssembly memory can move when
 * it grows, so anything returned as a view is copied before it leaves here.
 */
export class Engine {
  private constructor(
    private readonly module: MainModule,
    private readonly native: WasmEngine,
    readonly size: number,
  ) {}

  static async create(catalog: string): Promise<Engine> {
    const module = await createModule();
    const native = new module.Engine();
    const size = native.load(catalog);
    if (size === 0) throw new Error('The satellite catalogue is empty or unreadable.');
    return new Engine(module, native, size);
  }

  objects(): SpaceObject[] {
    return Array.from({ length: this.size }, (_, index) => {
      const info = this.native.info(index);
      return { ...info, index, name: String(info.name), designator: String(info.designator) };
    });
  }

  /** x y z vx vy vz for every object, in km and km/s. Zero where unknown. */
  propagate(time: number): Float32Array<ArrayBuffer> {
    return new Float32Array(this.native.propagate(time) as Float32Array);
  }

  state(index: number, time: number): ObjectState {
    return this.native.state(index, time);
  }

  /** Time for one revolution, in seconds. */
  objectPeriod(index: number): number {
    return this.native.info(index).periodMinutes * 60;
  }

  /** Points along one revolution centred on `time`, in km. */
  orbit(index: number, time: number, points: number): Float32Array {
    return new Float32Array(this.native.orbit(index, time, points) as Float32Array);
  }

  separation(a: number, b: number, start: number, step: number, count: number): number[] {
    return Array.from(this.native.separation(a, b, start, step, count) as Float64Array);
  }

  passes(index: number, site: Site, start: number, hours: number, minElevation: number): PassInfo[] {
    const list = this.native.passes(
      index, site.latitude, site.longitude, site.altitudeM, start, hours, minElevation,
    );
    const passes = [...list];
    list.delete();
    return passes;
  }

  screenOne(index: number, start: number, seconds: number, km: number): Conjunction[] {
    const list = this.native.screenOne(index, start, seconds, km);
    const found = [...list];
    list.delete();
    return found;
  }

  screenAll(start: number, seconds: number, km: number): Conjunction[] {
    const list = this.native.screenAll(start, seconds, km);
    const found = [...list];
    list.delete();
    return found;
  }

  /** Close approaches between two particular objects. */
  screenPair(a: number, b: number, start: number, seconds: number, km: number): Conjunction[] {
    return this.screenOne(a, start, seconds, km).filter((c) => c.second === b);
  }

  sunDirection(time: number): Vector {
    const d = this.module.sunDirection(time);
    return [d.x, d.y, d.z];
  }

  /** Angle the Earth has turned through, in radians. */
  greenwichAngle(time: number): number {
    return this.module.greenwichAngle(time);
  }

  maxCollisionProbability(missKm: number, combinedRadiusKm: number): number {
    return this.module.maxCollisionProbability(missKm, combinedRadiusKm);
  }
}
