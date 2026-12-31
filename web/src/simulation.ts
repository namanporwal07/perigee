import type { BreakupOutcome, BreakupPlan, Conjunction, Piece, SpaceObject } from './engine/engine';
import type { ScreeningPool } from './engine/screening';

export const RISK_HOURS = 24;
export const RISK_KM = 5;
export const SURVIVAL_YEARS = 50;
/** Colour of the pieces of each satellite. */
export const DEBRIS_COLORS = ['#ffd166', '#ff5c8a'] as const;
/** Leaves out the instant of the break-up, when everything is in one place. */
const SEARCH_DELAY = 10;

/** A break-up that is being shown, and the searches that belong to it. */
export class Simulation {
  progress = 0;
  readonly risks: Promise<Risk[]>;
  /** Years until each piece comes down, infinite if that is over SURVIVAL_YEARS. */
  readonly lifetimes: Promise<number[]>;
  private readonly abort = new AbortController();

  constructor(
    readonly plan: BreakupPlan,
    readonly outcome: BreakupOutcome,
    readonly pieces: readonly Piece[],
    pool: Pick<ScreeningPool, 'setBreakup' | 'screen' | 'lifetimes'>,
  ) {
    const { signal } = this.abort;
    pool.setBreakup(plan);
    this.lifetimes = pool.lifetimes(SURVIVAL_YEARS, signal);
    this.risks = pool
      .screen({
        debris: true, start: plan.time + SEARCH_DELAY, hours: RISK_HOURS, km: RISK_KM, signal,
        onProgress: (fraction) => (this.progress = fraction),
      })
      .then(rankRisks);
    // Whoever shows the results handles failures. This only stops the browser
    // complaining if nobody has asked yet.
    this.risks.catch(() => {});
    this.lifetimes.catch(() => {});
  }

  /** The satellites that no longer exist after the break-up. */
  get destroyed(): number[] {
    const { plan, outcome } = this;
    return [
      ...(outcome.targetDestroyed ? [plan.target] : []),
      ...(outcome.otherDestroyed && plan.cause === 'collision' ? [plan.other] : []),
    ];
  }

  stop(): void {
    this.abort.abort();
  }
}

/** One satellite that debris passes close to. */
export interface Risk {
  index: number;
  passes: number;
  closest: Conjunction;
}

/** Groups approaches by satellite, the most often threatened first. */
export function rankRisks(found: readonly Conjunction[]): Risk[] {
  const risks = new Map<number, Risk>();
  for (const c of found) {
    const risk = risks.get(c.first);
    if (!risk) {
      risks.set(c.first, { index: c.first, passes: 1, closest: c });
      continue;
    }
    risk.passes++;
    if (c.missKm < risk.closest.missKm) risk.closest = c;
  }
  return [...risks.values()].sort((a, b) => b.passes - a.passes || a.closest.missKm - b.closest.missKm);
}

/**
 * Spacecraft docked together all meet the same debris. This keeps the first of
 * each such group and says how many others there are.
 */
export function mergeDocked(risks: readonly Risk[]): (Risk & { docked: number })[] {
  const groups = new Map<string, Risk & { docked: number }>();
  for (const risk of [...risks].sort((a, b) => a.index - b.index)) {
    const key = `${risk.passes} ${risk.closest.second} ${Math.round(risk.closest.time)}`;
    const group = groups.get(key);
    if (group && Math.abs(group.closest.missKm - risk.closest.missKm) < 0.1) group.docked++;
    else groups.set(key, { ...risk, docked: 0 });
  }
  return [...groups.values()].sort((a, b) => b.passes - a.passes);
}

/** Share of the pieces still in orbit after this many years, from 0 to 1. */
export function survivors(lifetimes: readonly number[], years: number): number {
  if (lifetimes.length === 0) return 0;
  return lifetimes.filter((life) => life > years).length / lifetimes.length;
}

export const isRocket = (name: string): boolean => /R\/B|\bAKM\b|\bPKM\b/.test(name);
export const isDebris = (name: string): boolean => /\bDEB\b/.test(name);

/** Rough masses in kg. The public catalogue does not include them. */
const MASSES: readonly [RegExp, number][] = [
  [/^ISS \(ZARYA\)/, 420000],
  [/^CSS \(/, 90000],
  [/^HST$/, 11000],
  [/^ENVISAT/, 7800],
  [/DEB\b/, 2],
  [/^SL-16 R\/B/, 9000],
  [/^SL-8 R\/B/, 1400],
  [/^(CZ|ARIANE|FALCON|H-2|DELTA 4).*R\/B/, 4000],
  [/R\/B/, 2000],
  [/^STARLINK-[1-6]\d{0,3}\b/, 280],
  [/^STARLINK/, 700],
  [/^ONEWEB/, 150],
  [/^IRIDIUM/, 700],
  [/^(FLOCK|LEMUR|SPACEBEE|HAWK)/, 5],
  [/^COSMOS/, 1200],
];

export function guessMass(object: Pick<SpaceObject, 'name' | 'perigeeKm'>): number {
  const known = MASSES.find(([pattern]) => pattern.test(object.name));
  if (known) return known[1];
  return object.perigeeKm > 18000 ? 2500 : 500;
}

/**
 * Mass of junk that is just enough to destroy an object: NASA's threshold of
 * 40 J/g at 10 km/s, with a bit to spare.
 */
export function lethalMass(targetKg: number): number {
  const exact = (1.5 * targetKg * 40e3) / (0.5 * 10_000 ** 2);
  const digits = 10 ** Math.floor(Math.log10(exact));
  return Number((Math.ceil(exact / digits) * digits).toPrecision(1));
}

/** What is needed to repeat a simulation, for the address bar. */
export function planToLink(plan: BreakupPlan, objects: readonly SpaceObject[]): string {
  const link = new URLSearchParams({
    breakup: String(objects[plan.target].catalogNumber),
    cause: plan.cause,
    at: plan.time.toFixed(1),
    mass: String(plan.targetMass),
    seed: String(plan.seed),
  });
  if (plan.cause !== 'explosion') link.set('hit', String(plan.otherMass));
  if (plan.cause === 'collision') link.set('by', String(objects[plan.other].catalogNumber));
  return link.toString();
}

/** Whether a time is near enough to the measurement to predict anything at all. */
export function isPredictable(object: Pick<SpaceObject, 'epoch'>, time: number): boolean {
  return Math.abs(time - object.epoch) < 366 * 86400;
}

/** The reverse of planToLink. Links can hold anything, so everything is checked. */
export function planFromLink(
  link: URLSearchParams,
  objects: readonly SpaceObject[],
  indexOf: ReadonlyMap<number, number>,
): BreakupPlan | undefined {
  const positive = (name: string): number | undefined => {
    const value = Number(link.get(name));
    return value > 0 && Number.isFinite(value) ? value : undefined;
  };
  const cause = (['explosion', 'junk', 'collision'] as const).find((c) => c === link.get('cause'));
  const target = indexOf.get(Number(link.get('breakup') ?? NaN));
  const other = cause === 'collision' ? indexOf.get(Number(link.get('by') ?? NaN)) : 0;
  const time = positive('at');
  if (!cause || target === undefined || other === undefined || !time) return undefined;
  if (cause === 'collision' && other === target) return undefined;
  if (!isPredictable(objects[target], time)) return undefined;
  return makePlan(objects, {
    cause, target, other, time,
    targetMass: positive('mass'),
    otherMass: positive('hit'),
    seed: Math.floor(positive('seed') ?? 1),
  });
}

/** Fills in whatever was left out with sensible values. */
export function makePlan(
  objects: readonly SpaceObject[],
  given: Pick<BreakupPlan, 'cause' | 'target' | 'time'> & Partial<BreakupPlan>,
): BreakupPlan {
  const target = objects[given.target];
  const other = objects[given.other ?? 0];
  const collision = given.cause === 'collision';
  const targetMass = clampMass(given.targetMass ?? guessMass(target));
  return {
    cause: given.cause,
    time: given.time,
    target: given.target,
    targetMass,
    targetIsRocket: isRocket(target.name),
    other: collision ? other.index : 0,
    otherMass: clampMass(given.otherMass ?? (collision ? guessMass(other) : lethalMass(targetMass))),
    otherIsRocket: collision && isRocket(other.name),
    seed: (given.seed ?? 1) >>> 0,
  };
}

export const MIN_MASS = 0.001;
export const MAX_MASS = 1e6;
const clampMass = (kg: number): number => Math.min(MAX_MASS, Math.max(MIN_MASS, kg));
