import type { SpaceObject } from '../engine/engine';
import { searchObjects } from '../search';
import { byId, el } from './dom';

/** Search field with a keyboard-friendly list of matches. */
export function setUpSearch(objects: readonly SpaceObject[], onSelect: (index: number) => void): void {
  const input = byId<HTMLInputElement>('search');
  const list = byId<HTMLUListElement>('search-results');
  let matches: SpaceObject[] = [];
  let active = 0;

  const close = (): void => {
    list.hidden = true;
    input.setAttribute('aria-expanded', 'false');
    input.removeAttribute('aria-activedescendant');
  };
  const choose = (object: SpaceObject): void => {
    input.value = '';
    close();
    input.blur();
    onSelect(object.index);
  };
  const render = (): void => {
    matches = searchObjects(objects, input.value, 8);
    active = Math.min(active, Math.max(0, matches.length - 1));
    list.replaceChildren(
      ...matches.map((object, i) =>
        el(
          'li',
          {
            id: `match-${i}`,
            role: 'option',
            'aria-selected': i === active,
            // pointerdown, because the field loses focus before a click lands
            onpointerdown: (event) => {
              event.preventDefault();
              choose(object);
            },
          },
          el('span', { class: 'name' }, object.name),
          el('span', { class: 'row-note' }, String(object.catalogNumber)),
        ),
      ),
    );
    if (input.value.trim() && matches.length === 0) list.append(el('li', { class: 'note' }, 'Nothing found.'));
    list.hidden = !input.value.trim();
    input.setAttribute('aria-expanded', String(!list.hidden));
    if (matches.length > 0) input.setAttribute('aria-activedescendant', `match-${active}`);
  };

  input.addEventListener('input', () => {
    active = 0;
    render();
  });
  input.addEventListener('focus', render);
  input.addEventListener('blur', close);
  input.addEventListener('keydown', (event) => {
    if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
      event.preventDefault();
      const step = event.key === 'ArrowDown' ? 1 : -1;
      if (matches.length > 0) active = (active + step + matches.length) % matches.length;
      render();
    } else if (event.key === 'Enter' && matches[active]) {
      choose(matches[active]);
    } else if (event.key === 'Escape') {
      input.value = '';
      input.blur();
    }
  });
  document.addEventListener('keydown', (event) => {
    const typing = event.target instanceof HTMLInputElement;
    if (event.key === '/' && !typing) {
      event.preventDefault();
      input.focus();
    }
  });
}
