import { readFileSync } from 'node:fs';
import { beforeAll, describe, expect, it } from 'vitest';
import { Engine } from '../src/engine/engine';
import { hermiteWeights } from '../src/scene/hermite';

const ISS = `ISS (ZARYA)
1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927
2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537
`;
const EPOCH = Date.UTC(2008, 8, 20, 12, 25, 40, 104) / 1000;

/** Vallado's own cases, checked again here to prove the WebAssembly build. */
const verification = readFileSync(new URL('../../core/tests/data/sgp4-ver.tle', import.meta.url), 'utf8')
  .split('\n')
  .filter((line) => /^[12] /.test(line))
  .map((line) => line.slice(0, 69))
  .join('\n');

describe('the WebAssembly engine', () => {
  let engine: Engine;
  beforeAll(async () => {
    engine = await Engine.create(ISS);
  });

  it('reads the catalogue', () => {
    const [iss] = engine.objects();
    expect(iss).toMatchObject({ index: 0, name: 'ISS (ZARYA)', catalogNumber: 25544, designator: '1998-067A' });
    expect(iss.epoch).toBeCloseTo(EPOCH, 2);
    expect(iss.periodMinutes).toBeCloseTo(91.6, 1);
  });

  it('matches the published SGP4 test vectors', async () => {
    const verified = await Engine.create(verification);
    const sat5 = verified.objects().find((o) => o.catalogNumber === 5)!;
    const [x, y, z, vx, vy, vz] = verified.propagate(sat5.epoch + 360 * 60).slice(sat5.index * 6);
    // Rounded to float32 on the way out, so good to about a metre.
    expect([x, y, z].map((v) => v.toFixed(1))).toEqual(['-7154.0', '-3783.2', '-3536.2']);
    expect([vx, vy, vz].map((v) => v.toFixed(4))).toEqual(['4.7419', '-4.1518', '-2.0939']);
  });

  it('describes where the ISS is', () => {
    const state = engine.state(0, EPOCH);
    expect(state.valid).toBe(true);
    expect(state.altitudeKm).toBeGreaterThan(330);
    expect(state.altitudeKm).toBeLessThan(370);
    expect(state.speed).toBeCloseTo(7.7, 1);
    expect(Math.abs(state.latitude)).toBeLessThan(51.7);
  });

  it('interpolates between keyframes to within metres, as the shader does', () => {
    const a = engine.propagate(EPOCH);
    const b = engine.propagate(EPOCH + 60);
    const exact = engine.propagate(EPOCH + 25);
    const [p0, v0, p1, v1] = hermiteWeights(25 / 60, 60);
    for (const k of [0, 1, 2]) {
      const value = a[k] * p0 + a[k + 3] * v0 + b[k] * p1 + b[k + 3] * v1;
      expect(Math.abs(value - exact[k])).toBeLessThan(0.02);
    }
  });

  it('predicts plausible ISS passes over London', () => {
    const london = { latitude: 51.5, longitude: -0.17, altitudeM: 20 };
    const passes = engine.passes(0, london, EPOCH, 48, 10);
    expect(passes.length).toBeGreaterThan(4);
    for (const p of passes) {
      expect(p.rise).toBeLessThanOrEqual(p.peak);
      expect(p.peak).toBeLessThanOrEqual(p.set);
      expect(p.set - p.rise).toBeLessThan(8 * 60);
      expect(p.peakElevation).toBeGreaterThanOrEqual(10);
    }
  });

  it('finds docked spacecraft as flying together', async () => {
    const docked = await Engine.create(ISS + ISS.replace('ISS (ZARYA)', 'ISS (NAUKA)'));
    const found = docked.screenOne(0, EPOCH, 3600, 5);
    expect(found).toHaveLength(1);
    expect(found[0]).toMatchObject({ first: 0, second: 1, coMoving: true });
    expect(docked.screenAll(EPOCH, 3600, 5)).toHaveLength(1);
  });

  it('refuses an empty catalogue', async () => {
    await expect(Engine.create('<html>503</html>')).rejects.toThrow(/empty or unreadable/);
  });
});
