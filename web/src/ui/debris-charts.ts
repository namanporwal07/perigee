import type { Piece } from '../engine/engine';
import { distance, mass, percent, size } from '../format';
import { survivors } from '../simulation';
import { el, svg } from './dom';
import { niceCeiling } from './separation-chart';

const WIDTH = 320;
const LEFT = 52;
const RIGHT = 10;
const TOP = 10;
const BOTTOM = 38;
const ATMOSPHERE_KM = 100;
const MID_X = (LEFT + WIDTH - RIGHT) / 2;

const HIGHEST = { label: 'Highest point', color: '#c98500' };
const LOWEST = { label: 'Lowest point', color: '#3987e5' };

/** Whether there is enough in orbit to draw. */
export const canChart = (pieces: readonly Piece[]): boolean =>
  pieces.filter((p) => p.perigeeKm > ATMOSPHERE_KM).length >= 10;

/** The value that this share of the list is below. */
export function quantile(values: readonly number[], share: number): number {
  const sorted = [...values].sort((a, b) => a - b);
  return sorted[Math.min(sorted.length - 1, Math.floor(share * sorted.length))];
}

function pointerPosition(event: PointerEvent, root: Element, height: number): [x: number, y: number] {
  const box = root.getBoundingClientRect();
  return [((event.clientX - box.left) / box.width) * WIDTH, ((event.clientY - box.top) / box.height) * height];
}

/**
 * A Gabbard diagram, the usual picture of a break-up: every piece is two dots,
 * the highest and lowest points of its orbit, against the time for one lap.
 * They make an X, because a piece that was sped up still comes back to the
 * height it started from, and so does one that was slowed down.
 */
export function gabbardChart(pieces: readonly Piece[], onSelect: (piece: number) => void): HTMLElement {
  const HEIGHT = 230;
  // Leaves out what falls straight down, and the few pieces thrown so far that
  // they would squash all the others.
  const orbiting = pieces.map((p, i) => ({ ...p, i })).filter((p) => p.perigeeKm > ATMOSPHERE_KM);
  const minutes = orbiting.map((p) => p.periodMinutes);
  const [from, to] = [quantile(minutes, 0), quantile(minutes, 0.9)];
  const inside = orbiting.filter((p) => p.periodMinutes <= to);
  const top = niceCeiling(Math.max(...inside.map((p) => p.apogeeKm), 1));
  const span = Math.max(to - from, 0.1);
  const x = (period: number): number => LEFT + 4 + ((period - from) / span) * (WIDTH - LEFT - RIGHT - 8);
  const y = (km: number): number => HEIGHT - BOTTOM - (Math.max(0, km) / top) * (HEIGHT - TOP - BOTTOM);

  // Zero-length strokes with round ends. One element per colour draws far
  // faster than thousands of circles.
  const dots = (height: (p: Piece) => number, color: string): SVGElement =>
    svg('path', {
      class: 'dots', stroke: color,
      d: inside.map((p) => `M${x(p.periodMinutes).toFixed(1)},${y(height(p)).toFixed(1)}h0`).join(''),
    });
  const ring = (): SVGElement => svg('circle', { class: 'ring', r: 5, visibility: 'hidden' });
  const rings = [ring(), ring()];

  const root = svg(
    'svg',
    {
      viewBox: `0 0 ${WIDTH} ${HEIGHT}`, role: 'img', class: 'pickable',
      'aria-label': 'Highest and lowest point of each piece of debris, against the time it takes to go round',
    },
    ...[0, top / 2, top].flatMap((km) => [
      svg('line', { class: 'grid', x1: LEFT, x2: WIDTH - RIGHT, y1: y(km), y2: y(km) }),
      svg('text', { x: LEFT - 6, y: y(km) + 4, 'text-anchor': 'end' }, km === 0 ? '0 km' : km.toLocaleString('en-GB')),
    ]),
    ...[from, to].map((period, i) =>
      svg('text', { x: i === 0 ? LEFT : WIDTH - RIGHT, y: HEIGHT - BOTTOM + 16, 'text-anchor': i === 0 ? 'start' : 'end' },
        `${period.toFixed(0)} min`)),
    svg('text', { x: MID_X, y: HEIGHT - 5, 'text-anchor': 'middle' }, 'time for one orbit'),
    dots((p) => p.perigeeKm, LOWEST.color),
    dots((p) => p.apogeeKm, HIGHEST.color),
    ...rings,
  );
  const hint = 'Point at a dot, or press it to find that piece.';
  const readout = el('p', { class: 'note readout-line' }, hint);

  let nearest: (typeof inside)[number] | undefined;
  root.addEventListener('pointermove', (event) => {
    const [px, py] = pointerPosition(event, root, HEIGHT);
    let best = 15;
    nearest = undefined;
    for (const p of inside) {
      const dx = x(p.periodMinutes) - px;
      const d = Math.min(Math.hypot(dx, y(p.apogeeKm) - py), Math.hypot(dx, y(p.perigeeKm) - py));
      if (d < best) {
        best = d;
        nearest = p;
      }
    }
    const heights = nearest ? [nearest.apogeeKm, nearest.perigeeKm] : [];
    rings.forEach((r, i) => {
      r.setAttribute('visibility', nearest ? 'visible' : 'hidden');
      if (!nearest) return;
      r.setAttribute('cx', String(x(nearest.periodMinutes)));
      r.setAttribute('cy', String(y(heights[i])));
    });
    readout.textContent = nearest
      ? `${size(nearest.sizeM)} across, ${mass(nearest.massKg)}, thrown at ${Math.round(nearest.kick)} m/s`
      : hint;
  });
  root.addEventListener('click', () => nearest && onSelect(nearest.i));

  return el('figure', { class: 'chart' },
    el('figcaption', { class: 'legend' }, ...[HIGHEST, LOWEST].map(({ label, color }) =>
      el('span', {}, el('span', { class: 'swatch', style: `background:${color}` }), label))),
    root,
    readout);
}

/** Share of the debris still in orbit as the years go by. */
export function survivalChart(lifetimes: readonly number[], years: number): HTMLElement {
  const HEIGHT = 160;
  const REST = 25; // where the readout sits until someone points at the chart
  const x = (year: number): number => LEFT + (year / years) * (WIDTH - LEFT - RIGHT);
  const y = (share: number): number => HEIGHT - BOTTOM - share * (HEIGHT - TOP - BOTTOM);
  const steps = 200;
  const points = Array.from({ length: steps + 1 }, (_, i) => {
    const year = (i / steps) * years;
    return `${x(year).toFixed(1)},${y(survivors(lifetimes, year)).toFixed(1)}`;
  });
  const marker = svg('line', { class: 'marker', y1: TOP, y2: HEIGHT - BOTTOM });
  const dot = svg('circle', { class: 'dot', r: 4 });
  const root = svg(
    'svg',
    { viewBox: `0 0 ${WIDTH} ${HEIGHT}`, role: 'img', 'aria-label': 'Share of the debris still in orbit over time' },
    ...[0, 0.5, 1].flatMap((share) => [
      svg('line', { class: 'grid', x1: LEFT, x2: WIDTH - RIGHT, y1: y(share), y2: y(share) }),
      svg('text', { x: LEFT - 6, y: y(share) + 4, 'text-anchor': 'end' }, `${share * 100}%`),
    ]),
    ...[0, years / 2, years].map((year) =>
      svg('text', { x: x(year), y: HEIGHT - BOTTOM + 16, 'text-anchor': year === 0 ? 'start' : year === years ? 'end' : 'middle' },
        String(year))),
    svg('text', { x: MID_X, y: HEIGHT - 5, 'text-anchor': 'middle' }, 'years after the break-up'),
    svg('polyline', { class: 'line', points: points.join(' ') }),
    marker,
    dot,
  );
  const readout = el('output', { class: 'readout' });
  const show = (year: number): void => {
    const share = survivors(lifetimes, year);
    marker.setAttribute('x1', String(x(year)));
    marker.setAttribute('x2', String(x(year)));
    dot.setAttribute('cx', String(x(year)));
    dot.setAttribute('cy', String(y(share)));
    const when = year < 1 ? `${Math.round(year * 12)} months` : `${Math.round(year)} year${Math.round(year) === 1 ? '' : 's'}`;
    readout.textContent = `${percent(share)} after ${when}`;
  };
  root.addEventListener('pointermove', (event) => {
    const [px] = pointerPosition(event, root, HEIGHT);
    show(Math.min(years, Math.max(0, ((px - LEFT) / (WIDTH - LEFT - RIGHT)) * years)));
  });
  root.addEventListener('pointerleave', () => show(REST));
  show(REST);
  return el('figure', { class: 'chart' }, el('figcaption', {}, 'Still in orbit: ', readout), root);
}

/** A few words on one piece, for its own panel. */
export function pieceFacts(piece: Piece): [string, string][] {
  return [
    ['Size', size(piece.sizeM)],
    ['Mass', mass(piece.massKg)],
    ['Thrown out at', `${Math.round(piece.kick).toLocaleString('en-GB')} m/s`],
    ['Lowest point', piece.perigeeKm < ATMOSPHERE_KM ? 'in the atmosphere' : distance(piece.perigeeKm)],
    ['Highest point', distance(piece.apogeeKm)],
    ['One orbit', `${piece.periodMinutes.toFixed(1)} min`],
  ];
}
