import type { Conjunction, SpaceObject } from './engine/engine';
import type { ScreeningPool } from './engine/screening';

export const ALERT_HOURS = 72;

export interface WatchedObject {
  index: number;
  /** Undefined while the search is still running. */
  approaches?: Conjunction[];
}

/**
 * Looks for close approaches to the watched objects over the next three days,
 * and keeps the results as objects are added and removed.
 */
export class AlertWatcher {
  private readonly results = new Map<number, Conjunction[] | undefined>();
  private km: number;

  constructor(
    private readonly pool: Pick<ScreeningPool, 'screen'>,
    private readonly indexOf: ReadonlyMap<number, number>,
    private readonly now: () => number,
    private readonly onChange: () => void,
    km: number,
  ) {
    this.km = km;
  }

  get items(): WatchedObject[] {
    return [...this.results].map(([index, approaches]) => ({ index, approaches }));
  }

  /** `watched` holds catalogue numbers; any not in today's data are skipped. */
  update(watched: readonly number[], km: number): void {
    if (km !== this.km) this.results.clear();
    this.km = km;
    const wanted = new Set(watched.map((n) => this.indexOf.get(n)).filter((i) => i !== undefined));
    for (const index of this.results.keys()) if (!wanted.has(index)) this.results.delete(index);
    for (const index of wanted) if (!this.results.has(index)) void this.search(index);
    this.onChange();
  }

  private async search(index: number): Promise<void> {
    this.results.set(index, undefined);
    const km = this.km;
    const found = await this.pool.screen({ primary: index, start: this.now(), hours: ALERT_HOURS, km });
    // It may have been removed, or the distance changed, in the meantime.
    if (!this.results.has(index) || this.km !== km) return;
    // Docked spacecraft are not a danger to each other.
    this.results.set(index, found.filter((c) => !c.coMoving));
    this.onChange();
  }
}

/** The single nearest approach, for a one-line summary. */
export function nearest(approaches: readonly Conjunction[]): Conjunction | undefined {
  return approaches.reduce<Conjunction | undefined>((best, c) => (!best || c.missKm < best.missKm ? c : best), undefined);
}

export function partnerOf(c: Conjunction, index: number, objects: readonly SpaceObject[]): SpaceObject {
  return objects[c.first === index ? c.second : c.first];
}
