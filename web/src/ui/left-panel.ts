import { ALERT_HOURS, nearest, partnerOf } from '../alerts';
import type { App } from '../app';
import { distance, relative } from '../format';
import { type GroupId, GROUPS } from '../groups';
import { byId, el } from './dom';

export function setUpGroups(app: App): void {
  const counts = new Map<GroupId, number>();
  for (const group of app.groupOf) counts.set(group, (counts.get(group) ?? 0) + 1);
  byId('groups').append(
    ...GROUPS.map((group) =>
      el('label', { class: 'check' },
        el('input', {
          type: 'checkbox', id: `group-${group.id}`, checked: true,
          onchange: (event) => app.showGroup(group.id, (event.target as HTMLInputElement).checked),
        }),
        el('span', { class: 'swatch', style: `background:${group.color}` }),
        group.label,
        el('span', { class: 'count' }, (counts.get(group.id) ?? 0).toLocaleString('en-GB')))),
  );
}

/** Watched objects, each with its nearest upcoming approach. */
export function drawWatchlist(app: App): void {
  const items = app.alerts.items;
  const now = app.clock.now;
  const rows = items.map(({ index, approaches }) => {
    const object = app.objects[index];
    const upcoming = approaches?.filter((c) => c.time > now);
    const worst = upcoming && nearest(upcoming);
    let status: Node | string = 'Checking…';
    if (worst) {
      const others = upcoming.length > 1 ? `, and ${upcoming.length - 1} more` : '';
      status = el('span', {},
        el('span', { class: 'alert' }, distance(worst.missKm)),
        ` from ${partnerOf(worst, index, app.objects).name} ${relative(worst.time - now)}${others}`);
    } else if (upcoming) {
      status = 'Nothing close';
    }
    return el('li', {},
      el('button', {
        class: 'row', type: 'button',
        onclick: () => (worst ? app.selectConjunction(worst) : app.selectObject(index)),
      },
      el('span', { class: 'row-main' }, el('span', { class: 'name' }, object.name)),
      el('span', { class: 'row-note' }, status)));
  });
  byId('watchlist').replaceChildren(
    el('h3', {}, 'Close-approach alerts'),
    el('label', { class: 'check' },
      'Alert me within',
      el('select', {
        id: 'alert-km', style: 'width:auto;margin-left:auto',
        onchange: (event) => app.setAlertDistance(Number((event.target as HTMLSelectElement).value)),
      }, ...[1, 2, 5, 10].map((km) => el('option', { value: km, selected: km === app.settings.alertKm }, `${km} km`)))),
    rows.length > 0
      ? el('ul', { class: 'rows' }, ...rows)
      : el('p', { class: 'note' }, 'Find a satellite and add it to your watchlist to be told about close approaches.'),
    el('p', { class: 'note' }, `Covers the next ${ALERT_HOURS / 24} days.`),
  );
}
