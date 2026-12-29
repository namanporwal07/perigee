import type { SimClock } from '../clock';
import { localTime, utcTime } from '../format';
import { byId, el } from './dom';

const RATES: [rate: number, label: string][] = [
  [1, '1×'], [10, '10×'], [60, '60×'], [600, '600×'], [3600, '3600×'],
];

/** Clock, pause button and speed control. Returns a function that refreshes it. */
export function setUpTimeBar(clock: SimClock): () => void {
  const local = byId('clock-local');
  const utc = byId('clock-utc');
  const pause = byId<HTMLButtonElement>('pause');
  const live = byId<HTMLButtonElement>('live');
  const speeds = byId('speeds');

  const buttons = RATES.map(([rate, label]) =>
    el('button', { type: 'button', 'data-rate': rate, onclick: () => clock.setRate(rate), 'aria-label': `${rate} times normal speed` }, label),
  );
  speeds.append(...buttons);
  pause.addEventListener('click', () => clock.setPaused(!clock.paused));
  live.addEventListener('click', () => clock.goLive());
  for (const [id, seconds] of [['back', -600], ['forward', 600]] as const) {
    byId(id).addEventListener('click', () => clock.seek(clock.now + seconds));
  }
  document.addEventListener('keydown', (event) => {
    const target = event.target as HTMLElement;
    if (event.key === ' ' && !target.closest('input, button, a, select')) {
      event.preventDefault();
      clock.setPaused(!clock.paused);
    }
  });

  return () => {
    local.textContent = localTime(clock.now);
    utc.textContent = `${utcTime(clock.now)} UTC`;
    pause.textContent = clock.paused ? 'Play' : 'Pause';
    live.setAttribute('aria-pressed', String(clock.live));
    for (const button of buttons) button.setAttribute('aria-pressed', String(Number(button.dataset.rate) === clock.rate));
  };
}
