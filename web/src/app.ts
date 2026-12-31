import { AlertWatcher } from './alerts';
import { SimClock } from './clock';
import { type DataInfo, type PublishedConjunctions, toConjunctions } from './data';
import type { BreakupPlan, Conjunction, Engine, PassInfo, SpaceObject } from './engine/engine';
import type { ScreeningPool } from './engine/screening';
import { distance, relative } from './format';
import { type GroupId, groupOf } from './groups';
import type { GlobeScene } from './scene/scene';
import { loadSettings, type NamedSite, saveSettings, type Settings } from './settings';
import { DEBRIS_COLORS, isPredictable, makePlan, planFromLink, planToLink, Simulation } from './simulation';
import { byId } from './ui/dom';
import { Labels } from './ui/labels';
import { drawWatchlist, setUpGroups } from './ui/left-panel';
import { RightPanel } from './ui/right-panel';
import { setUpSearch } from './ui/search-box';
import { setUpTimeBar } from './ui/time-bar';

const REFRESH_MS = 250;
const PICK_RADIUS = 14;
const LEAD_IN = 20; // seconds of build-up before a close approach
const BREAKUP_LEAD_IN = 6;
/** Seconds after a break-up when time speeds up, because the debris spreads slowly. */
const SPEED_UP_AFTER = 3;
const SPREADING_RATE = 60;

type Selection =
  | { kind: 'none' }
  | { kind: 'object'; index: number }
  | { kind: 'conjunction'; conjunction: Conjunction }
  | { kind: 'breakup' };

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
  simulation: Simulation | undefined;
  /** Close passes in a normal day, if known. */
  readonly dailyApproaches: number | undefined;

  private selection: Selection = { kind: 'none' };
  private readonly hiddenGroups = new Set<GroupId>();
  private readonly panel: RightPanel;
  private readonly labels = new Labels(byId('labels'));
  private readonly refreshTimeBar: () => void;
  private hovered: number | undefined;
  private pointer: { x: number; y: number } | undefined;
  private lastRefresh = 0;
  private drawRequest = 0;
  private speedUpPending = false;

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
      this.dailyApproaches = (published.total / published.hours) * 24 || undefined;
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
      this.speedUpAfterBreakup();
      const now = this.clock.now;
      this.scene.render(now, this.clock.paused ? 0 : this.clock.rate);
      this.updateHover();
      this.updateLabels(now);
      if (timestamp - this.lastRefresh > REFRESH_MS) {
        this.lastRefresh = timestamp;
        this.refreshTimeBar();
        this.panel.refresh(now);
        this.refreshBanner(now);
      }
      requestAnimationFrame(frame);
    };
    requestAnimationFrame(frame);
  }

  /** Any object by index, including pieces of simulated debris. */
  objectAt(index: number): SpaceObject {
    if (index < this.objects.length) return this.objects[index];
    const { plan, outcome } = this.simulation!;
    const parent = index - this.objects.length < outcome.fromTarget ? plan.target : plan.other;
    return { ...this.engine.object(index), name: `Piece of ${this.objects[parent].name}` };
  }

  selectObject(index: number): void {
    this.selection = { kind: 'object', index };
    this.lookAt([index]);
    if (index < this.objects.length) this.panel.showObject(this.objects[index]);
    else this.panel.showPiece(this.objectAt(index), this.simulation!);
    this.revealPanel();
    this.setLink(`sat=${this.objectAt(index).catalogNumber}`);
  }

  /** Breaks up a satellite and watches it happen. */
  simulate(plan: BreakupPlan): void {
    const outcome = this.engine.breakUp(plan);
    this.simulation?.stop();
    if (!outcome.ok) {
      this.endSimulation();
      return;
    }
    const simulation = new Simulation(plan, outcome, this.engine.pieces(), this.pool);
    this.simulation = simulation;
    this.scene.setBreakup(plan, {
      time: plan.time,
      destroyed: simulation.destroyed,
      pieces: outcome.pieces,
      colorOf: (piece) => DEBRIS_COLORS[piece < outcome.fromTarget ? 0 : 1],
    });
    this.setLink(planToLink(plan, this.objects), true);
    this.showSimulation();
    this.replaySimulation();
  }

  /** Breaks up one object a few seconds from now, with the default settings. */
  breakUpNow(index: number): void {
    this.simulate(makePlan(this.objects, { cause: 'junk', target: index, time: this.clock.now + BREAKUP_LEAD_IN }));
  }

  /** What would happen if a close approach were a hit. */
  collide({ first, second, time }: Conjunction): void {
    this.simulate(makePlan(this.objects, { cause: 'collision', target: first, other: second, time }));
  }

  /** Goes back to the results of the running simulation. */
  showSimulation(): void {
    if (!this.simulation) return;
    this.selection = { kind: 'breakup' };
    this.panel.showBreakup(this.simulation);
    this.revealPanel();
    this.scene.setSelection(this.breakupParents(), this.clock.now);
  }

  replaySimulation(): void {
    const { time, target } = this.simulation!.plan;
    this.clock.seek(time - BREAKUP_LEAD_IN);
    this.clock.setRate(1);
    this.clock.setPaused(false);
    this.speedUpPending = true;
    this.whenDrawn(time - BREAKUP_LEAD_IN, () => this.scene.followBreakup(target));
  }

  endSimulation(): void {
    this.simulation?.stop();
    this.simulation = undefined;
    this.speedUpPending = false;
    this.engine.clearBreakup();
    this.pool.setBreakup(null);
    this.scene.setBreakup(null);
    this.clearSelection();
    this.clock.goLive();
  }

  selectConjunction(conjunction: Conjunction): void {
    this.selection = { kind: 'conjunction', conjunction };
    this.lookAt([conjunction.first, conjunction.second]);
    this.panel.showConjunction(conjunction);
    this.revealPanel();
    const [a, b] = [conjunction.first, conjunction.second].map((i) => this.objectAt(i).catalogNumber);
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

  /** Closes the current view, back to the simulation if there is one. */
  clearSelection(): void {
    this.scene.stopFollowing();
    if (this.simulation) {
      this.showSimulation();
      return;
    }
    this.selection = { kind: 'none' };
    this.scene.setSelection([], this.clock.now);
    this.panel.showOverview();
    this.setLink('');
  }

  toggleFollow(): void {
    if (this.scene.isFollowing) this.scene.stopFollowing();
    else if (this.selection.kind === 'object') this.scene.follow(this.selection.index);
    else if (this.selection.kind === 'breakup') this.scene.followBreakup(this.simulation!.plan.target);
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

  private breakupParents(): number[] {
    const { cause, target, other } = this.simulation!.plan;
    return cause === 'collision' ? [target, other] : [target];
  }

  private speedUpAfterBreakup(): void {
    if (!this.speedUpPending || !this.simulation) return;
    // If the speed or the time was changed meanwhile, leave it alone.
    const since = this.clock.now - this.simulation.plan.time;
    if (this.clock.rate !== 1 || Math.abs(since) > 60) this.speedUpPending = false;
    else if (since > SPEED_UP_AFTER) {
      this.speedUpPending = false;
      this.clock.setRate(SPREADING_RATE);
    }
  }

  /** Keeps it clear that what is on the globe is not real. */
  private refreshBanner(now: number): void {
    const banner = byId('simulation');
    banner.hidden = !this.simulation;
    if (!this.simulation) return;
    const since = now - this.simulation.plan.time;
    byId('simulation-text').textContent = `Simulation: ${since < 0 ? 'break-up' : 'broke up'} ${relative(-since)}`;
    byId('simulation-details').hidden = this.selection.kind === 'breakup';
  }

  private updateLabels(now: number): void {
    const items: { index: number; text: string; quiet?: boolean }[] = [];
    if (this.selection.kind === 'object') {
      items.push({ index: this.selection.index, text: this.objectAt(this.selection.index).name });
    } else if (this.selection.kind === 'conjunction') {
      const { first, second } = this.selection.conjunction;
      const km = this.engine.separation(first, second, now, 1, 1)[0];
      const apart = Number.isFinite(km) ? `, ${distance(km)} away` : '';
      items.push({ index: first, text: this.objectAt(first).name });
      items.push({ index: second, text: this.objectAt(second).name + apart });
    } else if (this.selection.kind === 'breakup') {
      const { plan, destroyed } = this.simulation!;
      const gone = (index: number): boolean => now >= plan.time && destroyed.includes(index);
      // Once the debris has spread out, the label would only be in the way.
      const parents = this.breakupParents().filter((i) => !gone(i));
      for (const index of parents) items.push({ index, text: this.objects[index].name });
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
    byId('simulation-details').addEventListener('click', () => this.showSimulation());
    byId('simulation-end').addEventListener('click', () => this.endSimulation());
    byId('zoom-in').addEventListener('click', () => this.scene.zoom(0.75));
    byId('zoom-out').addEventListener('click', () => this.scene.zoom(1 / 0.75));
  }

  private updateHover(): void {
    const tip = byId('hover');
    this.hovered = this.pointer && this.scene.pick(this.pointer.x, this.pointer.y, PICK_RADIUS);
    byId('globe').classList.toggle('over', this.hovered !== undefined);
    tip.hidden = this.hovered === undefined;
    if (this.hovered === undefined || !this.pointer) return;
    tip.textContent = this.objectAt(this.hovered).name;
    tip.style.transform = `translate(${this.pointer.x + 14}px, ${this.pointer.y + 14}px)`;
  }

  private setLink(hash: string, isSimulation = false): void {
    // While a simulation runs, the link stays on it.
    if (this.simulation && !isSimulation) return;
    // replaceState does not fire hashchange, so this cannot loop.
    history.replaceState(null, '', hash ? `#${hash}` : location.pathname + location.search);
  }

  /** Opens whatever the address bar points at. Returns false if nothing. */
  private openLink(): boolean {
    const link = new URLSearchParams(location.hash.slice(1));
    const plan = planFromLink(link, this.objects, this.indexOf);
    if (plan) {
      this.simulate(plan);
      return this.simulation !== undefined;
    }
    if (this.simulation) this.endSimulation();
    const find = (text: string | null): number | undefined => this.indexOf.get(Number(text ?? NaN));
    const index = find(link.get('sat'));
    if (index !== undefined) {
      this.selectObject(index);
      return true;
    }
    const [first, second] = (link.get('pair') ?? '').split(',').map(find);
    const tca = Number(link.get('tca'));
    if (first === undefined || second === undefined || !isPredictable(this.objects[first], tca)) return false;
    // Elements may have been updated since the link was made, so look again.
    const conjunction = this.engine
      .screenPair(first, second, tca - 1800, 3600, 50)
      .sort((a, b) => Math.abs(a.time - tca) - Math.abs(b.time - tca))[0];
    if (!conjunction) return false;
    this.selectConjunction(conjunction);
    return true;
  }
}
