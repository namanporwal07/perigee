import { describe, expect, it, vi } from 'vitest';
import { AlertWatcher, nearest } from '../src/alerts';
import type { Conjunction } from '../src/engine/engine';
import { mergeWindows, ScreeningPool, type TaskWorker } from '../src/engine/screening';
import type { ScreeningTask } from '../src/engine/screening.worker';

const approach = (over: Partial<Conjunction>): Conjunction => ({
  first: 0, second: 1, time: 0, missKm: 1, relativeSpeed: 10, coMoving: false, ...over,
});

/** Answers each task after a moment, and records what it was asked. */
function fakeWorker(log: ScreeningTask[], answer: (task: ScreeningTask) => Conjunction[]): TaskWorker {
  const worker: TaskWorker = {
    onmessage: null,
    postMessage(message) {
      if (!('primary' in message)) return;
      log.push(message);
      queueMicrotask(() => worker.onmessage?.({ data: { found: answer(message) } } as MessageEvent));
    },
  };
  return worker;
}

describe('ScreeningPool', () => {
  it('covers the whole window exactly once and reports progress', async () => {
    const log: ScreeningTask[] = [];
    const answer = (task: ScreeningTask): Conjunction[] => [approach({ time: task.start + 1 })];
    const pool = new ScreeningPool('', [fakeWorker(log, answer), fakeWorker(log, answer)]);
    const progress: number[] = [];
    const found = await pool.screen({ start: 1000, hours: 1.1, km: 5, onProgress: (f) => progress.push(f) });

    log.sort((a, b) => a.start - b.start);
    let expected = 1000;
    for (const task of log) {
      expect(task.start).toBeCloseTo(expected);
      expected += task.seconds;
    }
    expect(expected).toBeCloseTo(1000 + 1.1 * 3600);
    expect(progress.at(-1)).toBe(1);
    expect(found).toHaveLength(log.length);
    expect(found.map((c) => c.time)).toEqual([...found.map((c) => c.time)].sort((a, b) => a - b));
  });

  it('drops queued work when cancelled, and can still be used afterwards', async () => {
    const log: ScreeningTask[] = [];
    const pool = new ScreeningPool('', [fakeWorker(log, () => [])]);
    const controller = new AbortController();
    const cancelled = pool.screen({ start: 0, hours: 24, km: 5, signal: controller.signal });
    controller.abort(new Error('closed'));
    await expect(cancelled).rejects.toThrow('closed');
    expect(log.length).toBeLessThan(96);
    await expect(pool.screen({ start: 0, hours: 1, km: 5 })).resolves.toEqual([]);
  });

  it('passes on a worker error', async () => {
    const worker: TaskWorker = {
      onmessage: null,
      postMessage: (m) => 'catalog' in m || queueMicrotask(() => worker.onmessage?.({ data: { error: 'bad' } } as MessageEvent)),
    };
    await expect(new ScreeningPool('', [worker]).screen({ start: 0, hours: 0.1, km: 5 })).rejects.toThrow('bad');
  });
});

describe('mergeWindows', () => {
  it('keeps one entry per pair that flies together, at its closest', () => {
    const merged = mergeWindows([
      approach({ time: 9, coMoving: true, missKm: 3 }),
      approach({ time: 5, coMoving: true, missKm: 2 }),
      approach({ time: 7, second: 2 }),
      approach({ time: 1, second: 2 }),
    ]);
    expect(merged.map((c) => c.time)).toEqual([1, 5, 7]);
  });
});

describe('AlertWatcher', () => {
  const setUp = (km = 5) => {
    const finish: ((found: Conjunction[]) => void)[] = [];
    const screen = vi.fn(() => new Promise<Conjunction[]>((resolve) => finish.push(resolve)));
    const watcher = new AlertWatcher({ screen }, new Map([[25544, 0], [20580, 1]]), () => 0, () => {}, km);
    return { watcher, screen, finish };
  };
  const settle = () => new Promise((resolve) => setTimeout(resolve));

  it('searches once per object and ignores docked neighbours', async () => {
    const { watcher, screen, finish } = setUp();
    watcher.update([25544, 99999], 5); // 99999 is not in the catalogue
    watcher.update([25544], 5);
    expect(screen).toHaveBeenCalledTimes(1);
    finish[0]([approach({ coMoving: true }), approach({ missKm: 2 }), approach({ missKm: 0.5 })]);
    await settle();
    expect(watcher.items[0].approaches).toHaveLength(2);
    expect(nearest(watcher.items[0].approaches!)?.missKm).toBe(0.5);
  });

  it('ignores results that arrive after the distance changed', async () => {
    const { watcher, finish } = setUp();
    watcher.update([25544], 5);
    watcher.update([25544], 1);
    finish[0]([approach({ missKm: 4 })]);
    await settle();
    expect(watcher.items[0].approaches).toBeUndefined();
    finish[1]([]);
    await settle();
    expect(watcher.items[0].approaches).toEqual([]);
  });
});
