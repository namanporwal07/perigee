import type { Conjunction, SpaceObject } from '../engine/engine';
import { distance, localTime, relative } from '../format';
import { el } from './dom';

export interface ApproachListOptions {
  objects: readonly SpaceObject[];
  /** Leaves this object's own name out of each row. */
  about?: number;
  now: number;
  limit: number;
  onSelect: (conjunction: Conjunction) => void;
}

export function approachList(conjunctions: readonly Conjunction[], options: ApproachListOptions): HTMLElement {
  const { objects, about, now, limit, onSelect } = options;
  const shown = conjunctions.slice(0, limit);
  const rows = shown.map((c) => {
    const names = [c.first, c.second].filter((i) => i !== about).map((i) => objects[i].name);
    return el(
      'li',
      {},
      el(
        'button',
        { class: 'row', type: 'button', onclick: () => onSelect(c) },
        el('span', { class: 'row-main' }, ...names.map((name) => el('span', { class: 'name' }, name))),
        el('span', { class: 'row-value' }, distance(c.missKm)),
        el(
          'span',
          { class: 'row-note', title: localTime(c.time) },
          c.coMoving ? 'flying together' : `${relative(c.time - now)} · ${c.relativeSpeed.toFixed(1)} km/s`,
        ),
      ),
    );
  });
  const list = el('ul', { class: 'rows' }, ...rows);
  if (conjunctions.length <= limit) return list;
  return el(
    'div',
    {},
    list,
    el('p', { class: 'note' }, `Showing ${limit} of ${conjunctions.length.toLocaleString('en-GB')}.`),
  );
}
