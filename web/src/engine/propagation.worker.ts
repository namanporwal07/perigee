import { type BreakupPlan, Engine } from './engine';

/** `version` goes up with every change of debris, to tell old replies apart. */
export type PropagationRequest = { catalog: string } | { breakup: BreakupPlan | null } | { time: number; version: number };
export interface PropagationResult {
  time: number;
  version: number;
  states: Float32Array<ArrayBuffer>;
}

let engine: Promise<Engine> | undefined;

self.onmessage = async ({ data }: MessageEvent<PropagationRequest>) => {
  if ('catalog' in data) {
    engine = Engine.create(data.catalog);
    return;
  }
  if (!engine) return;
  const e = await engine;
  if ('breakup' in data) {
    if (data.breakup) e.breakUp(data.breakup);
    else e.clearBreakup();
    return;
  }
  const states = e.propagate(data.time);
  const result: PropagationResult = { ...data, states };
  self.postMessage(result, { transfer: [states.buffer] });
};
