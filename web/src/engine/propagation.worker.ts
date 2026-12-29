import { Engine } from './engine';

export type PropagationRequest = { catalog: string } | { time: number };
export interface PropagationResult {
  time: number;
  states: Float32Array<ArrayBuffer>;
}

let engine: Promise<Engine> | undefined;

self.onmessage = async ({ data }: MessageEvent<PropagationRequest>) => {
  if ('catalog' in data) {
    engine = Engine.create(data.catalog);
    return;
  }
  if (!engine) return;
  const states = (await engine).propagate(data.time);
  const result: PropagationResult = { time: data.time, states };
  self.postMessage(result, { transfer: [states.buffer] });
};
