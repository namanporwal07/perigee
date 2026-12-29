import { type Conjunction, Engine } from './engine';

export interface ScreeningTask {
  /** Catalogue index to check against everything, or null for every pair. */
  primary: number | null;
  start: number;
  seconds: number;
  km: number;
}
export type ScreeningRequest = { catalog: string } | ScreeningTask;
export type ScreeningReply = { found: Conjunction[] } | { error: string };

let engine: Promise<Engine> | undefined;

self.onmessage = async ({ data }: MessageEvent<ScreeningRequest>) => {
  if ('catalog' in data) {
    engine = Engine.create(data.catalog);
    return;
  }
  let reply: ScreeningReply;
  try {
    if (!engine) throw new Error('No catalogue loaded.');
    const e = await engine;
    const { primary, start, seconds, km } = data;
    reply = { found: primary === null ? e.screenAll(start, seconds, km) : e.screenOne(primary, start, seconds, km) };
  } catch (error) {
    reply = { error: error instanceof Error ? error.message : String(error) };
  }
  self.postMessage(reply);
};
