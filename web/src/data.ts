import type { Conjunction } from './engine/engine';

/** Written by the scheduled job each time it refreshes the data. */
export interface DataInfo {
  fetchedAt: string;
  source: 'celestrak' | 'synthetic';
}

export interface PublishedConjunctions {
  start: string;
  hours: number;
  threshold_km: number;
  objects: number;
  compute_seconds: number;
  /** Approaches found, of which only the closest are listed. */
  total: number;
  conjunctions: { a: number; b: number; tca: number; km: number; speed: number; together: boolean }[];
}

async function get(name: string): Promise<Response> {
  const response = await fetch(new URL(`data/${name}`, document.baseURI));
  if (!response.ok) throw new Error(`Could not load ${name} (${response.status}).`);
  return response;
}

export async function loadCatalog(): Promise<{ text: string; info: DataInfo }> {
  const [text, info] = await Promise.all([
    get('catalog.csv').then((r) => r.text()),
    get('info.json').then((r) => r.json() as Promise<DataInfo>),
  ]);
  return { text, info };
}

export async function loadConjunctions(): Promise<PublishedConjunctions | undefined> {
  try {
    return (await (await get('conjunctions.json')).json()) as PublishedConjunctions;
  } catch {
    return undefined; // the page can compute its own
  }
}

/** Converts published results, which use catalogue numbers, to indices. */
export function toConjunctions(
  published: PublishedConjunctions,
  indexOf: ReadonlyMap<number, number>,
): Conjunction[] {
  const out: Conjunction[] = [];
  for (const c of published.conjunctions) {
    const first = indexOf.get(c.a);
    const second = indexOf.get(c.b);
    if (first === undefined || second === undefined) continue;
    out.push({ first, second, time: c.tca, missKm: c.km, relativeSpeed: c.speed, coMoving: c.together });
  }
  return out;
}
