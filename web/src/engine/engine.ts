import createModule, {
  type BreakupRequest,
  type BreakupResult as BreakupOutcome,
  type Conjunction,
  type Engine as WasmEngine,
  type MainModule,
  type ObjectState,
  type PassInfo,
} from '../wasm/perigee.mjs';

export type { BreakupOutcome, Conjunction, ObjectState, PassInfo };

/** Everything that decides how a simulated break-up turns out. */
export type BreakupPlan = Omit<BreakupRequest, 'cause'> & { cause: 'explosion' | 'junk' | 'collision' };

/** One piece of simulated debris. */
export interface Piece {
  sizeM: number;
  massKg: number;
  /** How fast it was thrown out, m/s. */
  kick: number;
  perigeeKm: number;
  apogeeKm: number;
  periodMinutes: number;
}
const PIECE_FIELDS = 6;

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
    /** Number of catalogue objects. Any debris comes after them. */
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
    return Array.from({ length: this.size }, (_, index) => this.object(index));
  }

  object(index: number): SpaceObject {
    const info = this.native.info(index);
    return { ...info, index, name: String(info.name), designator: String(info.designator) };
  }

  /** Adds simulated debris, with indices that follow on from the catalogue. */
  breakUp(plan: BreakupPlan): BreakupOutcome {
    return this.native.breakUp(plan);
  }

  clearBreakup(): void {
    this.native.clearBreakup();
  }

  pieces(): Piece[] {
    const values = this.native.pieces() as Float32Array;
    return Array.from({ length: values.length / PIECE_FIELDS }, (_, i) => {
      const [sizeM, massKg, kick, perigeeKm, apogeeKm, periodMinutes] = values.subarray(i * PIECE_FIELDS);
      return { sizeM, massKg, kick, perigeeKm, apogeeKm, periodMinutes };
    });
  }

  /** Years until each piece of debris comes down, or infinity. */
  lifetimes(maxYears: number): number[] {
    return Array.from(this.native.lifetimes(maxYears) as Float64Array);
  }

  /**
   * x y z vx vy vz for the catalogue and then any debris, in km and km/s. Zero
   * where unknown.
   */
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

  /** Close approaches between the debris and the catalogue. */
  screenDebris(start: number, seconds: number, km: number): Conjunction[] {
    const list = this.native.screenDebris(start, seconds, km);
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
