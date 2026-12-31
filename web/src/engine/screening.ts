import type { BreakupPlan, Conjunction } from './engine';
import type { ScreeningReply, ScreeningRequest, Task } from './screening.worker';

const HOUR = 3600;

/** The part of Worker that the pool uses, so that tests can supply a fake. */
export interface TaskWorker {
  postMessage(message: ScreeningRequest): void;
  onmessage: ((event: MessageEvent<ScreeningReply>) => void) | null;
}

export interface ScreeningOptions {
  /** Checks one object against the rest, instead of every pair. */
  primary?: number;
  /** Checks simulated debris against the catalogue. */
  debris?: boolean;
  start: number;
  hours: number;
  km: number;
  onProgress?: (fraction: number) => void;
  signal?: AbortSignal;
}

type Answer = Exclude<ScreeningReply, { error: string }>;

interface QueuedTask {
  task: Task;
  signal: AbortSignal | undefined;
  resolve: (answer: Answer) => void;
  reject: (reason: unknown) => void;
}

/**
 * Shares close-approach searches between Web Workers. Time windows are
 * independent, so a long search is cut into short windows. That needs no shared
 * memory, which matters because GitHub Pages cannot send the headers that
 * browsers require before allowing it.
 */
export class ScreeningPool {
  private readonly queue: QueuedTask[] = [];
  private idle: TaskWorker[];

  constructor(catalog: string, private readonly workers: readonly TaskWorker[]) {
    this.idle = [...workers];
    for (const worker of workers) worker.postMessage({ catalog });
  }

  static withWebWorkers(catalog: string): ScreeningPool {
    // One core is left for drawing.
    const count = Math.min(8, Math.max(1, (navigator.hardwareConcurrency || 2) - 1));
    const workers = Array.from(
      { length: count },
      () => new Worker(new URL('./screening.worker.ts', import.meta.url), { type: 'module' }),
    );
    return new ScreeningPool(catalog, workers);
  }

  /** Gives every worker the same debris, or takes it away again. */
  setBreakup(plan: BreakupPlan | null): void {
    // A busy worker gets to this after its current task.
    for (const worker of this.workers) worker.postMessage({ breakup: plan });
  }

  /** Years until each piece of debris comes down. */
  async lifetimes(maxYears: number, signal?: AbortSignal): Promise<number[]> {
    const answer = await this.enqueue({ lifetimes: maxYears }, signal);
    return 'years' in answer ? answer.years : [];
  }

  async screen({ primary, debris, start, hours, km, onProgress, signal }: ScreeningOptions): Promise<Conjunction[]> {
    const total = hours * HOUR;
    const slice = primary === undefined ? HOUR / 4 : 6 * HOUR;
    const count = Math.ceil(total / slice);
    let done = 0;
    const parts = await Promise.all(
      Array.from({ length: count }, async (_, i) => {
        const offset = i * slice;
        const seconds = Math.min(slice, total - offset);
        const what = debris ? 'debris' : (primary ?? 'everything');
        const answer = await this.enqueue({ primary: what, start: start + offset, seconds, km }, signal);
        onProgress?.(++done / count);
        return 'found' in answer ? answer.found : [];
      }),
    );
    return mergeWindows(parts.flat());
  }

  private enqueue(task: Task, signal: AbortSignal | undefined): Promise<Answer> {
    return new Promise((resolve, reject) => {
      this.queue.push({ task, signal, resolve, reject });
      this.dispatch();
    });
  }

  private dispatch(): void {
    while (this.queue.length > 0) {
      // Drop cancelled work without waiting for a free worker.
      const { signal } = this.queue[0];
      if (signal?.aborted) {
        this.queue.shift()!.reject(signal.reason);
        continue;
      }
      const worker = this.idle.pop();
      if (!worker) return;
      const { task, resolve, reject } = this.queue.shift()!;
      worker.onmessage = ({ data }) => {
        this.idle.push(worker);
        if ('error' in data) reject(new Error(data.error));
        else resolve(data);
        this.dispatch();
      };
      worker.postMessage(task);
    }
  }
}

/** Sorts by time and keeps only the closest moment of pairs that fly together. */
export function mergeWindows(found: Conjunction[]): Conjunction[] {
  const together = new Map<string, Conjunction>();
  const crossing: Conjunction[] = [];
  for (const c of found) {
    if (!c.coMoving) {
      crossing.push(c);
      continue;
    }
    const key = `${c.first}/${c.second}`;
    const previous = together.get(key);
    if (!previous || c.missKm < previous.missKm) together.set(key, c);
  }
  return [...crossing, ...together.values()].sort((a, b) => a.time - b.time);
}
