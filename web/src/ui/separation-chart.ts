import { distance } from '../format';
import { el, svg } from './dom';

const WIDTH = 320;
const HEIGHT = 150;
const LEFT = 58;
const RIGHT = 10;
const TOP = 12;
const BOTTOM = 26;

/** Rounds up to 1, 2 or 5 times a power of ten, for the top of an axis. */
export function niceCeiling(value: number): number {
  const power = 10 ** Math.floor(Math.log10(value));
  const step = [1, 2, 5, 10].find((m) => m * power >= value) ?? 10;
  return step * power;
}

/**
 * Distance between two objects around their closest approach. Returns the chart
 * and a function that moves its time marker.
 */
export function separationChart(
  separation: readonly number[],
  halfSpan: number,
): { element: HTMLElement; setTime: (offset: number) => void } {
  const max = niceCeiling(Math.max(...separation.filter(Number.isFinite), 0.001));
  const x = (offset: number): number => LEFT + ((offset + halfSpan) / (2 * halfSpan)) * (WIDTH - LEFT - RIGHT);
  const y = (km: number): number => HEIGHT - BOTTOM - (km / max) * (HEIGHT - TOP - BOTTOM);
  const offsetAt = (i: number): number => (i / (separation.length - 1)) * 2 * halfSpan - halfSpan;
  const path = separation
    .map((km, i) => (Number.isFinite(km) ? `${x(offsetAt(i)).toFixed(1)},${y(km).toFixed(1)}` : ''))
    .filter(Boolean)
    .join(' ');

  const marker = svg('line', { class: 'marker', y1: TOP, y2: HEIGHT - BOTTOM });
  const dot = svg('circle', { class: 'dot', r: 4 });
  const root = svg(
    'svg',
    { viewBox: `0 0 ${WIDTH} ${HEIGHT}`, role: 'img', 'aria-label': 'Distance between the two objects over time' },
    ...[0, max / 2, max].flatMap((km) => [
      svg('line', { class: 'grid', x1: LEFT, x2: WIDTH - RIGHT, y1: y(km), y2: y(km) }),
      svg('text', { x: LEFT - 6, y: y(km) + 4, 'text-anchor': 'end' }, km === 0 ? '0' : `${km.toLocaleString('en-GB')} km`),
    ]),
    ...[-halfSpan, 0, halfSpan].map((t) =>
      svg(
        'text',
        { x: x(t), y: HEIGHT - 8, 'text-anchor': t < 0 ? 'start' : t > 0 ? 'end' : 'middle' },
        t === 0 ? 'closest' : `${t > 0 ? '+' : '−'}${Math.abs(t)} s`,
      ),
    ),
    svg('polyline', { class: 'line', points: path }),
    marker,
    dot,
  );
  const readout = el('output', { class: 'readout' });
  const element = el('figure', { class: 'chart' }, el('figcaption', {}, 'Distance apart ', readout), root);

  let hovering = false;
  const show = (offset: number): void => {
    const position = ((offset + halfSpan) / (2 * halfSpan)) * (separation.length - 1);
    const i = Math.floor(position);
    const inside = position >= 0 && i < separation.length - 1;
    for (const part of [marker, dot]) part.setAttribute('visibility', inside ? 'visible' : 'hidden');
    if (!inside) {
      readout.textContent = '';
      return;
    }
    const km = separation[i] + (separation[i + 1] - separation[i]) * (position - i);
    marker.setAttribute('x1', String(x(offset)));
    marker.setAttribute('x2', String(x(offset)));
    dot.setAttribute('cx', String(x(offset)));
    dot.setAttribute('cy', String(y(km)));
    readout.textContent = `${distance(km)} at ${offset < 0 ? '−' : '+'}${Math.abs(offset).toFixed(0)} s`;
  };
  root.addEventListener('pointermove', (event) => {
    const box = root.getBoundingClientRect();
    const px = ((event.clientX - box.left) / box.width) * WIDTH;
    hovering = true;
    const clamped = Math.min(WIDTH - RIGHT, Math.max(LEFT, px));
    show(((clamped - LEFT) / (WIDTH - LEFT - RIGHT)) * 2 * halfSpan - halfSpan);
  });
  root.addEventListener('pointerleave', () => (hovering = false));

  return {
    element,
    setTime: (offset) => {
      if (!hovering) show(offset);
    },
  };
}
