import type { BreakupPlan } from '../engine/engine';
import type { PropagationRequest, PropagationResult } from '../engine/propagation.worker';

export interface KeyframePair {
  start: PropagationResult;
  end: PropagationResult;
}

type StateWorker = Pick<Worker, 'postMessage' | 'onmessage'>;

/**
 * Seconds of simulated time between keyframes. At normal speed one keyframe a
 * minute keeps the interpolation within metres. When time runs fast they are
 * spread out so the worker can keep up; an error of 0.1 km cannot be seen.
 */
export function keyframeSpacing(rate: number): number {
  if (rate <= 60) return 60;
  return rate <= 600 ? 120 : 240;
}

/**
 * Keeps the keyframes on either side of the current time ready, plus the next
 * one. A worker runs SGP4 for the whole catalogue only when a new keyframe is
 * needed, which is once a minute at normal speed.
 */
export class Keyframes {
  private readonly ready = new Map<number, PropagationResult>();
  private readonly pending = new Set<number>();
  private wanted: number[] = [];
  private version = 0;

  constructor(private readonly worker: StateWorker, catalog: string) {
    this.send({ catalog });
    worker.onmessage = ({ data }: MessageEvent<PropagationResult>) => {
      if (data.version !== this.version) return; // from before the debris changed
      this.pending.delete(data.time);
      if (this.wanted.includes(data.time)) this.ready.set(data.time, data);
    };
  }

  /** Adds the debris of a break-up to every keyframe from now on. */
  setBreakup(plan: BreakupPlan | null): void {
    this.version++;
    this.ready.clear();
    this.pending.clear();
    this.send({ breakup: plan });
  }

  /** The pair around `time`, or undefined while it is being computed. */
  around(time: number, rate: number): KeyframePair | undefined {
    const spacing = keyframeSpacing(rate);
    const first = Math.floor(time / spacing) * spacing;
    this.wanted = [first, first + spacing, first + 2 * spacing];
    for (const t of this.ready.keys()) if (!this.wanted.includes(t)) this.ready.delete(t);
    for (const t of this.wanted) {
      if (this.ready.has(t) || this.pending.has(t)) continue;
      this.pending.add(t);
      this.send({ time: t, version: this.version });
    }
    const start = this.ready.get(first);
    const end = this.ready.get(first + spacing);
    return start && end ? { start, end } : undefined;
  }

  private send(request: PropagationRequest): void {
    this.worker.postMessage(request);
  }
}
