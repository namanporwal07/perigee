import { describe, expect, it } from 'vitest';
import { SimClock } from '../src/clock';
import type { SpaceObject } from '../src/engine/engine';
import type { PropagationRequest } from '../src/engine/propagation.worker';
import { compass, distance, duration, latLon, odds, relative, utcTime } from '../src/format';
import { fleetOf, groupOf } from '../src/groups';
import { Keyframes, keyframeSpacing } from '../src/scene/keyframes';
import { searchObjects } from '../src/search';
import { DEFAULTS, parseSettings } from '../src/settings';
import { niceCeiling } from '../src/ui/separation-chart';

const object = (name: string, over: Partial<SpaceObject> = {}): SpaceObject => ({
  index: 0, name, designator: '', catalogNumber: 1, epoch: 0, inclination: 0, eccentricity: 0,
  perigeeKm: 500, apogeeKm: 500, periodMinutes: 95, ...over,
});

describe('SimClock', () => {
  it('does not jump when the speed changes or it is paused', () => {
    let real = 100;
    const clock = new SimClock(() => real);
    expect(clock.live).toBe(true);
    real += 10;
    clock.setRate(60);
    real += 10;
    expect(clock.now).toBe(110 + 600);
    clock.setPaused(true);
    real += 1000;
    expect(clock.now).toBe(710);
    clock.setPaused(false);
    real += 1;
    expect(clock.now).toBe(770);
    clock.goLive();
    expect(clock.now).toBe(real);
    clock.seek(5);
    expect(clock.live).toBe(false);
  });
});

describe('Keyframes', () => {
  it('asks for each keyframe once and keeps only those it needs', () => {
    const asked: number[] = [];
    const worker = {
      onmessage: null as Worker['onmessage'],
      postMessage: (m: PropagationRequest) => {
        if ('time' in m) asked.push(m.time);
      },
    };
    const reply = (time: number, version = 0) =>
      worker.onmessage!.call({} as Worker, { data: { time, version, states: new Float32Array(6) } } as MessageEvent);
    const frames = new Keyframes(worker as unknown as Worker, '');

    expect(frames.around(130, 1)).toBeUndefined();
    expect(frames.around(131, 1)).toBeUndefined();
    expect(asked).toEqual([120, 180, 240]);
    [120, 180, 240].forEach((t) => reply(t));
    expect(frames.around(130, 1)).toMatchObject({ start: { time: 120 }, end: { time: 180 } });
    // The next minute is already there, so nothing waits.
    expect(frames.around(181, 1)).toMatchObject({ start: { time: 180 }, end: { time: 240 } });
    expect(asked).toEqual([120, 180, 240, 300]);
    // A late reply for a time that is no longer needed is thrown away.
    frames.around(9000, 1);
    reply(300);
    expect(frames.around(301, 1)).toBeUndefined();

    // Adding debris makes everything out of date, including replies on their way.
    frames.setBreakup(null);
    asked.length = 0;
    expect(frames.around(301, 1)).toBeUndefined();
    expect(asked).toEqual([300, 360, 420]);
    [300, 360].forEach((t) => reply(t, 0));
    expect(frames.around(301, 1)).toBeUndefined();
    [300, 360].forEach((t) => reply(t, 1));
    expect(frames.around(301, 1)).toBeDefined();
  });

  it('spreads keyframes out when time runs fast', () => {
    expect([1, 60, 600, 3600].map(keyframeSpacing)).toEqual([60, 60, 120, 240]);
  });
});

describe('search', () => {
  const objects = [object('STARLINK-25544'), object('ISS (ZARYA)', { catalogNumber: 25544 }), object('PROGRESS ISS')];
  it('puts exact numbers first, then names starting with the query', () => {
    expect(searchObjects(objects, '25544', 5).map((o) => o.name)).toEqual(['ISS (ZARYA)', 'STARLINK-25544']);
    expect(searchObjects(objects, ' iss', 5).map((o) => o.name)).toEqual(['ISS (ZARYA)', 'PROGRESS ISS']);
    expect(searchObjects(objects, ' ', 5)).toEqual([]);
    expect(searchObjects(objects, 'S', 1)).toHaveLength(1);
  });
});

describe('groups', () => {
  it('sorts objects by name and height', () => {
    expect(groupOf(object('STARLINK-1007'))).toBe('constellation');
    expect(groupOf(object('FENGYUN 1C DEB'))).toBe('debris');
    expect(groupOf(object('CZ-5B R/B'))).toBe('debris');
    expect(groupOf(object('GPS BIIF-3', { perigeeKm: 20100 }))).toBe('high');
    expect(groupOf(object('HST'))).toBe('other');
    expect(groupOf(object('DEBUT (ORIZURU)'))).toBe('other');
  });
  it('does not count fragments as part of a fleet', () => {
    expect(fleetOf('STARLINK-1007')).toBe('STARLINK');
    expect(fleetOf('ONEWEB-0082 DEB')).toBeUndefined();
  });
});

describe('settings', () => {
  it('survives missing or damaged storage', () => {
    for (const bad of [null, '', '{', 'null', '[]', '{"site":{"latitude":999},"watched":"x","alertKm":7}']) {
      expect(parseSettings(bad)).toEqual(DEFAULTS);
    }
  });
  it('keeps valid values', () => {
    const saved = { site: { name: 'Home', latitude: 49.6, longitude: 6.1, altitudeM: 300 }, watched: [5], alertKm: 1 };
    expect(parseSettings(JSON.stringify(saved))).toEqual(saved);
  });
});

describe('formatting', () => {
  it('writes values the way people say them', () => {
    expect(distance(0.0174)).toBe('17 m');
    expect(distance(5.643)).toBe('5.64 km');
    expect(distance(35786.4)).toBe('35,786 km');
    expect(relative(11520)).toBe('in 3 h 12 min');
    expect(relative(-300)).toBe('5 min ago');
    expect(relative(200000)).toBe('in 2 d 7 h');
    expect(duration(227)).toBe('3 min 47 s');
    expect(compass(350)).toBe('N');
    expect(compass(225)).toBe('SW');
    expect(odds(3.7e-5)).toBe('1 in 27,000');
    expect(odds(1)).toBe('very likely');
    expect(latLon(-33.9, 18.4)).toBe('33.90° S, 18.40° E');
    expect(utcTime(1798550640)).toBe('2026-12-29 13:24:00');
  });
  it('picks round numbers for the top of an axis', () => {
    expect([0.7, 1, 13, 480, 820].map(niceCeiling)).toEqual([1, 1, 20, 500, 1000]);
  });
});
