import { describe, expect, it, vi } from 'vitest';
import { type BreakupPlan, type Conjunction, Engine, type SpaceObject } from '../src/engine/engine';
import { about, mass, percent, size } from '../src/format';
import {
  guessMass, lethalMass, makePlan, mergeDocked, planFromLink, planToLink, rankRisks, Simulation, survivors,
} from '../src/simulation';
import { quantile } from '../src/ui/debris-charts';

const CATALOG = `ISS (ZARYA)
1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927
2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537
VANGUARD 1
1 00005U 58002B   00179.78495062  .00000023  00000-0  28098-4 0  4753
2 00005  34.2682 348.7242 1859667 331.7664  19.3264 10.82419157413667
`;
const EPOCH = Date.UTC(2008, 8, 20, 12, 25, 40, 104) / 1000;

const object = (index: number, name: string, catalogNumber: number, perigeeKm = 800): SpaceObject => ({
  index, name, catalogNumber, designator: '', epoch: 1_798_000_000, inclination: 0, eccentricity: 0,
  perigeeKm, apogeeKm: 850, periodMinutes: 100,
});
const objects = [object(0, 'SL-16 R/B', 22566), object(1, 'STARLINK-1234', 45000), object(2, 'SES-1', 36516, 35786)];
const indexOf = new Map(objects.map((o) => [o.catalogNumber, o.index]));
const approach = (first: number, missKm: number): Conjunction => ({
  first, second: 99, time: 0, missKm, relativeSpeed: 10, coMoving: false,
});

describe('plans', () => {
  it('fills in masses that destroy the target', () => {
    const plan = makePlan(objects, { cause: 'junk', target: 0, time: 5 });
    expect(plan).toMatchObject({ targetMass: 9000, targetIsRocket: true, otherIsRocket: false, seed: 1 });
    // Energy per gram at 10 km/s, against NASA's threshold of 40 J/g.
    for (const kg of [0.5, 280, 9000, 420000]) {
      const energy = (0.5 * lethalMass(kg) * 10_000 ** 2) / (kg * 1000);
      expect(energy).toBeGreaterThan(40);
      expect(energy).toBeLessThan(130);
    }
    expect(guessMass(objects[1])).toBe(280);
    expect(guessMass(objects[2])).toBe(2500);
  });

  it('survives a trip through the address bar', () => {
    for (const plan of [
      makePlan(objects, { cause: 'explosion', target: 1, time: 1_798_000_000.5, targetMass: 123.4, seed: 7 }),
      makePlan(objects, { cause: 'junk', target: 0, time: 1_798_000_000 }),
      makePlan(objects, { cause: 'collision', target: 0, other: 1, time: 1_798_000_000, otherMass: 300 }),
    ]) {
      const back = planFromLink(new URLSearchParams(planToLink(plan, objects)), objects, indexOf);
      // An explosion does not need the other mass.
      expect({ ...back, otherMass: 0 }).toEqual({ ...plan, otherMass: 0 });
      if (plan.cause !== 'explosion') expect(back!.otherMass).toBe(plan.otherMass);
    }
  });

  it('rejects links that make no sense', () => {
    for (const link of [
      '', 'sat=22566', 'breakup=22566', 'breakup=1&cause=junk&at=5', 'breakup=22566&cause=magic&at=5',
      'breakup=22566&cause=junk&at=soon', 'breakup=22566&cause=junk&at=1e300', 'breakup=22566&cause=collision&at=5&by=22566', 'breakup=22566&cause=collision&at=5',
    ]) {
      expect(planFromLink(new URLSearchParams(link), objects, indexOf), link).toBeUndefined();
    }
    const silly = planFromLink(new URLSearchParams('breakup=22566&cause=junk&at=1798000000&mass=-3&hit=1e99&seed=x'), objects, indexOf)!;
    expect(silly.targetMass).toBe(9000);
    expect(silly.otherMass).toBe(1e6);
    expect(silly.seed).toBe(1);
  });
});

describe('results', () => {
  it('groups approaches by satellite', () => {
    const risks = rankRisks([approach(3, 4), approach(5, 2), approach(3, 1), approach(7, 0.5)]);
    expect(risks.map((r) => [r.index, r.passes, r.closest.missKm])).toEqual([[3, 2, 1], [7, 1, 0.5], [5, 1, 2]]);
  });

  it('lists docked spacecraft once', () => {
    const risks = rankRisks([approach(3, 0.5), approach(3, 1), approach(8, 0.5), approach(8, 1), approach(5, 0.5)]);
    expect(mergeDocked(risks).map((r) => [r.index, r.passes, r.docked])).toEqual([[3, 2, 1], [5, 1, 0]]);
  });

  it('counts what is left after a time', () => {
    const lifetimes = [0, 1, 10, Infinity];
    expect([0, 1, 5, 50].map((t) => survivors(lifetimes, t))).toEqual([0.75, 0.5, 0.5, 0.25]);
    expect(quantile([5, 1, 3, 2, 4], 0.5)).toBe(3);
  });

  it('stops its searches when it ends', async () => {
    const signals: (AbortSignal | undefined)[] = [];
    const pool = {
      setBreakup: vi.fn(),
      screen: vi.fn(async ({ signal }: { signal?: AbortSignal }) => (signals.push(signal), [approach(1, 1)])),
      lifetimes: vi.fn(async (_: number, signal?: AbortSignal) => (signals.push(signal), [1])),
    };
    const plan = makePlan(objects, { cause: 'junk', target: 0, time: 100 });
    const outcome = {
      ok: true, pieces: 1, fromTarget: 1, minSize: 0.1, countOver1cm: 9, relativeSpeed: 10, energy: 50,
      targetDestroyed: true, otherDestroyed: true,
    };
    const simulation = new Simulation(plan, outcome, [], pool);
    expect(simulation.destroyed).toEqual([0]); // the junk is not in the catalogue
    expect(pool.screen.mock.calls[0][0]).toMatchObject({ debris: true, start: 110 });
    expect(await simulation.risks).toHaveLength(1);
    simulation.stop();
    expect(signals.every((s) => s?.aborted)).toBe(true);
  });

  it('formats sizes and shares', () => {
    expect([size(0.052), size(1.25), mass(0.0123), mass(3.21), mass(1234)]).toEqual(['5 cm', '1.3 m', '12 g', '3.2 kg', '1,234 kg']);
    expect([percent(0), percent(0.001), percent(0.48), percent(0.999), percent(1)]).toEqual(['0%', 'under 1%', '48%', 'over 99%', '100%']);
    expect(about(243_447)).toBe('240,000');
  });
});

describe('the engine', () => {
  const plan: BreakupPlan = {
    cause: 'junk', time: EPOCH, target: 0, targetMass: 1000, targetIsRocket: false,
    other: 0, otherMass: 5, otherIsRocket: false, seed: 1,
  };

  it('adds debris after the catalogue and takes it away again', async () => {
    const engine = await Engine.create(CATALOG);
    const before = engine.propagate(EPOCH + 60);
    const outcome = engine.breakUp(plan);
    expect(outcome).toMatchObject({ ok: true, targetDestroyed: true, fromTarget: outcome.pieces });
    expect(outcome.pieces).toBeGreaterThan(1000);
    const pieces = engine.pieces();
    expect(pieces).toHaveLength(outcome.pieces);
    expect(pieces.reduce((sum, p) => sum + p.massKg, 0)).toBeLessThanOrEqual(1000);

    // Everything starts where the satellite was.
    const states = engine.propagate(EPOCH);
    expect(states).toHaveLength((2 + outcome.pieces) * 6);
    for (let i = 2; i < 2 + outcome.pieces; i += 50) {
      if (states[i * 6] === 0) continue;
      expect(Math.hypot(...[0, 1, 2].map((k) => states[i * 6 + k] - states[k]))).toBeLessThan(0.2);
    }
    expect(engine.object(2).periodMinutes).toBeCloseTo(pieces[0].periodMinutes, 3);

    engine.clearBreakup();
    expect(engine.propagate(EPOCH + 60)).toEqual(before);
  });

  it('makes the same debris every time, so that workers agree', async () => {
    const [a, b] = await Promise.all([Engine.create(CATALOG), Engine.create(CATALOG)]);
    a.breakUp({ ...plan, seed: 5 });
    a.breakUp(plan);
    b.breakUp(plan);
    expect(a.pieces()).toEqual(b.pieces());
    expect(a.lifetimes(5)).toEqual(b.lifetimes(5));
  });

  it('screens debris against the catalogue only', async () => {
    const engine = await Engine.create(CATALOG);
    const { pieces } = engine.breakUp({ ...plan, cause: 'explosion' });
    // Right after the break-up every piece is next to the satellite, which no
    // longer exists if it exploded.
    expect(engine.screenDebris(EPOCH + 1, 60, 50).filter((c) => c.first === 0)).toEqual([]);
    // The normal searches carry on as if nothing had happened.
    expect(engine.screenAll(EPOCH, 3600, 50).every((c) => c.second < 2)).toBe(true);
    expect(engine.state(0, EPOCH + 60).valid).toBe(true);
    expect(engine.lifetimes(1)).toHaveLength(pieces);
  });

  it('reports failure when the satellite has no position', async () => {
    const engine = await Engine.create(CATALOG.replace('-11606-4', ' 45000-0')); // far more drag
    expect(engine.breakUp(plan).ok).toBe(true);
    expect(engine.breakUp({ ...plan, time: EPOCH + 86400 * 60 }).ok).toBe(false);
    expect(engine.pieces()).toEqual([]);
  });
});
