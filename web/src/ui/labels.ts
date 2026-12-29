import type { GlobeScene } from '../scene/scene';
import { el } from './dom';

/** Rings and names drawn over the globe for the objects that matter now. */
export class Labels {
  private readonly pool: HTMLElement[] = [];

  constructor(private readonly layer: HTMLElement) {}

  update(scene: GlobeScene, items: readonly { index: number; text: string; quiet?: boolean }[]): void {
    while (this.pool.length < items.length) {
      const label = el('div', { class: 'label' }, el('i'), el('span'));
      this.pool.push(label);
      this.layer.append(label);
    }
    // When two labels would overlap, the later one goes below its object.
    const placed: { x: number; y: number }[] = [];
    this.pool.forEach((label, i) => {
      const item = items[i];
      const at = item && scene.project(item.index);
      label.hidden = !at?.visible;
      if (!item || !at?.visible) return;
      const crowded = placed.some((p) => Math.abs(p.x - at.x) < 140 && Math.abs(p.y - at.y) < 24);
      placed.push(at);
      label.style.transform = `translate(${at.x.toFixed(1)}px, ${at.y.toFixed(1)}px)`;
      label.classList.toggle('below', crowded);
      label.classList.toggle('quiet', Boolean(item.quiet));
      const text = label.lastElementChild!;
      if (text.textContent !== item.text) text.textContent = item.text;
    });
  }
}
