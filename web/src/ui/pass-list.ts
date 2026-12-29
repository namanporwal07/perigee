import type { PassInfo } from '../engine/engine';
import { compass, duration, localTime } from '../format';
import { el } from './dom';

export function passList(passes: readonly PassInfo[], onSelect: (pass: PassInfo) => void): HTMLElement {
  return el(
    'ul',
    { class: 'rows' },
    ...passes.map((pass) =>
      el(
        'li',
        {},
        el(
          'button',
          { class: 'row', type: 'button', onclick: () => onSelect(pass) },
          el('span', { class: 'row-main' }, el('span', { class: 'name' }, localTime(pass.rise))),
          el('span', { class: 'row-value', title: 'Highest point above the horizon' }, `${Math.round(pass.peakElevation)}°`),
          el(
            'span',
            { class: 'row-note' },
            `${duration(pass.set - pass.rise)}, ${compass(pass.riseAzimuth)} to ${compass(pass.setAzimuth)}`,
            pass.visible && el('b', { class: 'tag' }, 'visible by eye'),
          ),
        ),
      ),
    ),
  );
}
