import { AlertWatcher } from './alerts';
import { SimClock } from './clock';
import { type DataInfo, type PublishedConjunctions, toConjunctions } from './data';
import type { Conjunction, Engine, PassInfo, SpaceObject } from './engine/engine';
import type { ScreeningPool } from './engine/screening';
import { distance, relative } from './format';
import { type GroupId, groupOf } from './groups';
import type { GlobeScene } from './scene/scene';
import { loadSettings, type NamedSite, saveSettings, type Settings } from './settings';
import { byId } from './ui/dom';
import { Labels } from './ui/labels';
import { drawWatchlist, setUpGroups } from './ui/left-panel';
import { RightPanel } from './ui/right-panel';
import { setUpSearch } from './ui/search-box';
import { setUpTimeBar } from './ui/time-bar';

const REFRESH_MS = 250;
const PICK_RADIUS = 14;
const LEAD_IN = 20; // seconds of build-up before a close approach

type Selection =
  | { kind: 'none' }
  | { kind: 'object'; index: number }
  | { kind: 'conjunction'; conjunction: Conjunction };

interface Overview {
  conjunctions: Conjunction[];
  description: string;
}

/** Holds the page's state and connects the engine, the globe and the panels. */
export class App {
  readonly clock = new SimClock();
  readonly groupOf: GroupId[];
  readonly alerts: AlertWatcher;
  settings: Settings = loadSettings();
  overview: Overview | undefined;

  private selection: Selection = { kind: 'none' };
  private readonly hiddenGroups = new Set<GroupId>();
  private readonly panel: RightPanel;
  private readonly labels = new Labels(byId('labels'));
  private readonly refreshTimeBar: () => void;
  private hovered: number | undefined;
  private pointer: { x: number; y: number } | undefined;
  private lastRefresh = 0;
  private drawRequest = 0;

  constructor(
    readonly engine: Engine,
    readonly objects: readonly SpaceObject[],
    readonly scene: GlobeScene,
    readonly pool: ScreeningPool,
    private readonly indexOf: ReadonlyMap<number, number>,
    info: DataInfo,
    published: PublishedConjunctions | undefined,
  ) {
    this.groupOf = objects.map(groupOf);
    if (published) {
      const pairs = (published.objects * (published.objects - 1)) / 2;
      this.overview = {
        conjunctions: toConjunctions(published, indexOf),
        description:
          `${published.objects.toLocaleString('en-GB')} objects (${Math.round(pairs / 1e6)} million pairs) checked over ` +
          `${published.hours} hours, in ${Math.round(published.compute_seconds)} s on the build server.`,
      };
    }

    const age = Date.parse(info.fetchedAt) / 1000 - Date.now() / 1000;
    byId('summary').textContent = info.source === 'synthetic'
      ? `${objects.length.toLocaleString('en-GB')} made-up objects, for testing only.`
      : `${objects.length.toLocaleString('en-GB')} objects in orbit. Data from CelesTrak, fetched ${relative(age)}.`;

    this.panel = new RightPanel(this);
    this.refreshTimeBar = setUpTimeBar(this.clock);
    this.alerts = new AlertWatcher(pool, indexOf, () => Date.now() / 1000, () => drawWatchlist(this), this.settings.alertKm);
    setUpGroups(this);
    setUpSearch(objects, (index) => this.selectObject(index));
    this.setUpPointer();

    scene.setSite(this.settings.site);
    scene.faceSite(this.settings.site, this.clock.now);
    this.alerts.update(this.settings.watched, this.settings.alertKm);
    if (!this.openLink()) this.panel.showOverview();
    window.addEventListener('hashchange', () => this.openLink());
  }

  start(): void {
    const frame = (timestamp: number): void => {
      const now = this.clock.now;
      this.scene.render(now, this.clock.paused ? 0 : this.clock.rate);
      this.updateHover();
      this.updateLabels(now);
      if (timestamp - this.lastRefresh > REFRESH_MS) {
        this.lastRefresh = timestamp;
        this.refreshTimeBar();
        this.panel.refresh(now);
      }
      requestAnimationFrame(frame);
    };
    requestAnimationFrame(frame);
  }

  selectObject(index: number): void {
    this.selection = { kind: 'object', index };
    this.lookAt([index]);
    this.panel.showObject(this.objects[index]);
    this.revealPanel();
    this.setLink(`sat=${this.objects[index].catalogNumber}`);
  }

  selectConjunction(conjunction: Conjunction): void {
    this.selection = { kind: 'conjunction', conjunction };
    this.lookAt([conjunction.first, conjunction.second]);
    this.panel.showConjunction(conjunction);
    this.revealPanel();
    const [a, b] = [conjunction.first, conjunction.second].map((i) => this.objects[i].catalogNumber);
    this.setLink(`pair=${a},${b}&tca=${Math.round(conjunction.time)}`);
  }

  /** Jumps to just before a close approach and flies along with the pair. */
  watchConjunction(conjunction: Conjunction): void {
    this.clock.seek(conjunction.time - LEAD_IN);
    this.clock.setRate(1);
    this.clock.setPaused(false);
    // The keyframes for the new time take a moment to arrive.
    this.whenDrawn(conjunction.time - LEAD_IN, () => {
      this.scene.setSelection([conjunction.first, conjunction.second], this.clock.now);
      this.scene.followEncounter(conjunction.first, conjunction.second);
    });
  }

  /** Jumps to the highest point of a pass. */
  showPass(index: number, pass: PassInfo): void {
    this.clock.seek(pass.peak);
    this.clock.setRate(1);
    this.lookAt([index]);
  }

  clearSelection(): void {
    this.selection = { kind: 'none' };
    this.scene.setSelection([], this.clock.now);
    this.scene.stopFollowing();
    this.panel.showOverview();
    this.setLink('');
  }

  toggleFollow(): void {
    if (this.scene.isFollowing || this.selection.kind !== 'object') this.scene.stopFollowing();
    else this.scene.follow(this.selection.index);
  }

  showGroup(group: GroupId, shown: boolean): void {
    if (shown) this.hiddenGroups.delete(group);
    else this.hiddenGroups.add(group);
    this.scene.cloud.setShown((i) => !this.hiddenGroups.has(this.groupOf[i]));
  }

  isWatched(catalogNumber: number): boolean {
    return this.settings.watched.includes(catalogNumber);
  }

  toggleWatched(catalogNumber: number): void {
    const watched = this.isWatched(catalogNumber)
      ? this.settings.watched.filter((n) => n !== catalogNumber)
      : [...this.settings.watched, catalogNumber];
    this.changeSettings({ watched });
    this.alerts.update(watched, this.settings.alertKm);
  }

  setAlertDistance(alertKm: number): void {
    this.changeSettings({ alertKm });
    this.alerts.update(this.settings.watched, alertKm);
  }

  setSite(site: NamedSite): void {
    this.changeSettings({ site });
    this.scene.setSite(site);
    this.scene.faceSite(site, this.clock.now);
  }

  /** Checks every pair in the catalogue, using all of this computer's cores. */
  async searchEverything(hours: number, onProgress: (fraction: number) => void, signal: AbortSignal): Promise<void> {
    const started = performance.now();
    const conjunctions = await this.pool.screen({ start: this.clock.now, hours, km: 5, onProgress, signal });
    const seconds = (performance.now() - started) / 1000;
    const pairs = (this.objects.length * (this.objects.length - 1)) / 2;
    this.overview = {
      conjunctions,
      description:
        `${this.objects.length.toLocaleString('en-GB')} objects (${Math.round(pairs / 1e6)} million pairs) checked over ` +
        `${hours} hours, in ${seconds.toFixed(1)} s in your browser.`,
    };
  }

  /** On a phone the panel is further down the page, so scroll to it. */
  private revealPanel(): void {
    if (matchMedia('(max-width: 760px)').matches) byId('right').scrollIntoView({ block: 'start' });
  }

  /** Draws the orbits of these objects and turns the globe to the first. */
  private lookAt(indices: readonly number[]): void {
    const { now } = this.clock;
    this.scene.setSelection(indices, now);
    this.scene.stopFollowing();
    this.whenDrawn(now, () => this.scene.faceObject(indices[0]));
  }

  private changeSettings(change: Partial<Settings>): void {
    this.settings = { ...this.settings, ...change };
    saveSettings(this.settings);
  }

  private whenDrawn(time: number, action: () => void): void {
    // Only the latest request matters if the user has moved on meanwhile.
    const request = ++this.drawRequest;
    const check = (): void => {
      if (request !== this.drawRequest) return;
      if (this.scene.hasDrawn(time)) action();
      else requestAnimationFrame(check);
    };
    check();
  }

  private updateLabels(now: number): void {
    const items: { index: number; text: string; quiet?: boolean }[] = [];
    if (this.selection.kind === 'object') {
      items.push({ index: this.selection.index, text: this.objects[this.selection.index].name });
    } else if (this.selection.kind === 'conjunction') {
      const { first, second } = this.selection.conjunction;
      const km = this.engine.separation(first, second, now, 1, 1)[0];
      const apart = Number.isFinite(km) ? `, ${distance(km)} away` : '';
      items.push({ index: first, text: this.objects[first].name });
      items.push({ index: second, text: this.objects[second].name + apart });
    } else {
      for (const { index } of this.alerts.items) items.push({ index, text: this.objects[index].name, quiet: true });
    }
    this.labels.update(this.scene, items);
  }

  private setUpPointer(): void {
    const canvas = byId<HTMLCanvasElement>('globe');
    let pressed: { x: number; y: number } | undefined;
    const locate = (event: PointerEvent): { x: number; y: number } => {
      const box = canvas.getBoundingClientRect();
      return { x: event.clientX - box.left, y: event.clientY - box.top };
    };
    canvas.addEventListener('pointermove', (event) => {
      this.pointer = event.pointerType === 'mouse' && event.buttons === 0 ? locate(event) : undefined;
    });
    canvas.addEventListener('pointerleave', () => (this.pointer = undefined));
    canvas.addEventListener('pointerdown', (event) => (pressed = locate(event)));
    canvas.addEventListener('pointerup', (event) => {
      const at = locate(event);
      // A drag turns the globe; only a still click selects.
      if (!pressed || Math.hypot(at.x - pressed.x, at.y - pressed.y) > 5) return;
      const index = this.scene.pick(at.x, at.y, event.pointerType === 'touch' ? PICK_RADIUS * 2 : PICK_RADIUS);
      if (index !== undefined) this.selectObject(index);
    });
    byId('zoom-in').addEventListener('click', () => this.scene.zoom(0.75));
    byId('zoom-out').addEventListener('click', () => this.scene.zoom(1 / 0.75));
  }

  private updateHover(): void {
    const tip = byId('hover');
    this.hovered = this.pointer && this.scene.pick(this.pointer.x, this.pointer.y, PICK_RADIUS);
    byId('globe').classList.toggle('over', this.hovered !== undefined);
    tip.hidden = this.hovered === undefined;
    if (this.hovered === undefined || !this.pointer) return;
    tip.textContent = this.objects[this.hovered].name;
    tip.style.transform = `translate(${this.pointer.x + 14}px, ${this.pointer.y + 14}px)`;
  }

  private setLink(hash: string): void {
    // replaceState does not fire hashchange, so this cannot loop.
    history.replaceState(null, '', hash ? `#${hash}` : location.pathname + location.search);
  }

  /** Opens whatever the address bar points at. Returns false if nothing. */
  private openLink(): boolean {
    const link = new URLSearchParams(location.hash.slice(1));
    const find = (text: string | null): number | undefined => this.indexOf.get(Number(text ?? NaN));
    const index = find(link.get('sat'));
    if (index !== undefined) {
      this.selectObject(index);
      return true;
    }
    const [first, second] = (link.get('pair') ?? '').split(',').map(find);
    const tca = Number(link.get('tca'));
    if (first === undefined || second === undefined || !tca) return false;
    // Elements may have been updated since the link was made, so look again.
    const conjunction = this.engine
      .screenPair(first, second, tca - 1800, 3600, 50)
      .sort((a, b) => Math.abs(a.time - tca) - Math.abs(b.time - tca))[0];
    if (!conjunction) return false;
    this.selectConjunction(conjunction);
    return true;
  }
}
