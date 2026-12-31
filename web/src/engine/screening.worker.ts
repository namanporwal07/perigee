import { type BreakupPlan, type Conjunction, Engine } from './engine';

export interface ScreeningTask {
  /** A catalogue index to check against everything, or what to check instead. */
  primary: number | 'everything' | 'debris';
  start: number;
  seconds: number;
  km: number;
}
export type Task = ScreeningTask | { lifetimes: number };
export type ScreeningRequest = { catalog: string } | { breakup: BreakupPlan | null } | Task;
export type ScreeningReply = { found: Conjunction[] } | { years: number[] } | { error: string };

let engine: Promise<Engine> | undefined;

function run(e: Engine, task: Task): ScreeningReply {
  if ('lifetimes' in task) return { years: e.lifetimes(task.lifetimes) };
  const { primary, start, seconds, km } = task;
  if (primary === 'everything') return { found: e.screenAll(start, seconds, km) };
  if (primary === 'debris') return { found: e.screenDebris(start, seconds, km) };
  return { found: e.screenOne(primary, start, seconds, km) };
}

self.onmessage = async ({ data }: MessageEvent<ScreeningRequest>) => {
  if ('catalog' in data) {
    engine = Engine.create(data.catalog);
    return;
  }
  if ('breakup' in data) {
    // Every worker makes the same debris from the same seed, which is quicker
    // than sending it.
    const e = await engine;
    if (data.breakup) e?.breakUp(data.breakup);
    else e?.clearBreakup();
    return;
  }
  let reply: ScreeningReply;
  try {
    if (!engine) throw new Error('No catalogue loaded.');
    reply = run(await engine, data);
  } catch (error) {
    reply = { error: error instanceof Error ? error.message : String(error) };
  }
  self.postMessage(reply);
};
