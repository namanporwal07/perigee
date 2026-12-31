import { ALERT_HOURS } from '../alerts';
import type { App } from '../app';
import type { Conjunction, SpaceObject } from '../engine/engine';
import { distance, latLon, localTime, odds, relative, utcTime } from '../format';
import { fleetOf } from '../groups';
import { isValidSite } from '../settings';
import { type Simulation, SURVIVAL_YEARS } from '../simulation';
import { approachList } from './approach-list';
import { breakupPanel, SIMULATION_NOTE } from './breakup-panel';
import { pieceFacts } from './debris-charts';
import { byId, el, facts } from './dom';
import { passList } from './pass-list';
import { separationChart } from './separation-chart';

const PASS_HOURS = 72;
const MIN_ELEVATION = 10;
const OBJECT_SEARCH_KM = 10;
const COMBINED_RADIUS_KM = 0.01;
const CHART_HALF_SPAN = 60;

const ACCURACY_NOTE =
  'Public orbit data is only good to about a kilometre at best, and gets worse with age, so treat these as things to look at, not as warnings to act on.';

function lifeText(years: number): string {
  if (years === Infinity) return `Stays up for more than ${SURVIVAL_YEARS} years.`;
  if (years * 365.25 < 1) return 'Falls into the atmosphere within a day.';
  if (years < 1) return `Comes down after about ${Math.round(years * 365.25)} days.`;
  return `Comes down after about ${Math.round(years)} year${Math.round(years) === 1 ? '' : 's'}.`;
}

/**
 * The panel on the right. It shows the closest approaches of the day, one
 * object, one close approach, or a simulated break-up.
 */
export class RightPanel {
  private readonly root = byId('right');
  /** Called a few times a second to refresh live values in the current view. */
  private tick: (now: number) => void = () => {};
  /** Cancels searches that belong to a view that has been closed. */
  private abort = new AbortController();

  private showFleets = false;
  private tab: 'passes' | 'approaches' = 'passes';

  constructor(private readonly app: App) {}

  refresh(now: number): void {
    this.tick(now);
  }

  private show(...content: (Node | string)[]): AbortSignal {
    this.abort.abort();
    this.abort = new AbortController();
    this.tick = () => {};
    this.root.replaceChildren(...content);
    this.root.scrollTop = 0;
    return this.abort.signal;
  }

  showOverview(): void {
    const { app } = this;
    const list = el('div');
    const status = el('p', { class: 'note' });
    const progress = el('progress', { max: 1, value: 0, hidden: true, 'aria-label': 'Search progress' });
    const run = el('button', { type: 'button' }, 'Search the next 6 hours in this browser');

    const draw = (): void => {
      const { overview } = app;
      if (!overview) {
        status.textContent = 'No results yet.';
        list.replaceChildren();
        return;
      }
      const now = app.clock.now;
      const candidates = overview.conjunctions.filter((c) => {
        if (c.coMoving || c.time < now) return false;
        const fleet = fleetOf(app.objects[c.first].name);
        return this.showFleets || !fleet || fleet !== fleetOf(app.objects[c.second].name);
      });
      candidates.sort((a, b) => a.missKm - b.missKm);
      status.textContent = overview.description;
      list.replaceChildren(
        candidates.length > 0
          ? approachList(candidates, { objects: app.objects, now, limit: 25, onSelect: (c) => app.selectConjunction(c) })
          : el('p', { class: 'note' }, 'No approaches left in this window. Run a new search to look further ahead.'),
      );
    };

    const signal = this.show(
      this.breakupIdeas(),
      el('section', {},
        el('h2', {}, 'Closest approaches coming up'),
        status,
        el('label', { class: 'check' },
          el('input', {
            type: 'checkbox', id: 'show-fleets', checked: this.showFleets,
            onchange: (event) => {
              this.showFleets = (event.target as HTMLInputElement).checked;
              draw();
            },
          }),
          'Include pairs from the same constellation'),
        list,
        run,
        progress,
        el('p', { class: 'note' }, ACCURACY_NOTE)),
    );
    run.addEventListener('click', async () => {
      run.disabled = true;
      progress.hidden = false;
      try {
        await app.searchEverything(6, (fraction) => (progress.value = fraction), signal);
        draw();
      } catch (error) {
        if (!signal.aborted) status.textContent = `The search failed: ${String(error)}`;
      }
      run.disabled = false;
      progress.hidden = true;
    });
    draw();
  }

  /** Good targets to try the break-up simulator on. */
  private breakupIdeas(): Node {
    const { app } = this;
    // Old Soviet rocket stages are what experts worry about most: 9 tonnes
    // each, dead, and in a crowded orbit where debris lasts for centuries.
    const rocket = app.objects.find((o) => o.name.startsWith('SL-16 R/B') && o.perigeeKm > 800 && o.apogeeKm < 900);
    const starlink = app.objects.find((o) => o.name.startsWith('STARLINK') && o.perigeeKm > 450);
    const idea = (label: string, object: SpaceObject | undefined): HTMLElement | undefined =>
      object && el('button', { type: 'button', onclick: () => app.breakUpNow(object.index) }, label);
    return el('section', {},
      el('h2', {}, 'Break something up'),
      el('p', { class: 'note' }, 'See where the debris would go and which satellites it would threaten. Choose any satellite on the globe, or try one of these.'),
      el('div', { class: 'bar' }, idea('A 9-tonne dead rocket', rocket), idea('A Starlink satellite', starlink)));
  }

  showBreakup(simulation: Simulation): void {
    let signal: AbortSignal | undefined;
    const { content, tick } = breakupPanel(this.app, simulation, () => signal!);
    signal = this.show(...content);
    this.tick = tick;
    tick();
  }

  showPiece(object: SpaceObject, simulation: Simulation): void {
    const { app } = this;
    const piece = simulation.pieces[object.index - app.objects.length];
    const follow = el('button', { type: 'button', onclick: () => app.toggleFollow() });
    const life = el('p', { class: 'note' });
    const signal = this.show(
      el('section', {},
        el('div', { class: 'head' },
          el('h2', {}, object.name),
          el('button', { type: 'button', onclick: () => app.clearSelection() }, 'Back')),
        el('div', { class: 'bar' }, follow),
        facts(...pieceFacts(piece)),
        life,
        el('p', { class: 'note' }, SIMULATION_NOTE)),
    );
    void simulation.lifetimes.then((years) => {
      if (!signal.aborted) life.textContent = lifeText(years[object.index - app.objects.length]);
    }).catch(() => {});
    this.tick = () => (follow.textContent = app.scene.isFollowing ? 'Stop following' : 'Follow');
    this.tick(app.clock.now);
  }

  showObject(object: SpaceObject): void {
    const { app } = this;
    const live = { place: el('span'), altitude: el('span'), speed: el('span'), light: el('span') };
    const watch = el('button', { type: 'button', onclick: () => app.toggleWatched(object.catalogNumber) });
    const follow = el('button', { type: 'button', onclick: () => app.toggleFollow() });
    const body = el('div', { class: 'stack' });
    const tabs = (['passes', 'approaches'] as const).map((id) =>
      el('button', {
        type: 'button', role: 'tab', id: `tab-${id}`,
        onclick: () => {
          this.tab = id;
          openTab();
        },
      }, id === 'passes' ? 'Passes over me' : 'Close approaches'));

    const signal = this.show(
      el('section', {},
        el('div', { class: 'head' },
          el('div', {},
            el('h2', {}, object.name),
            el('p', { class: 'note' }, `Catalogue number ${object.catalogNumber}, launch ${object.designator || 'unknown'}`)),
          el('button', { type: 'button', onclick: () => app.clearSelection() }, 'Close')),
        el('div', { class: 'bar' }, follow, watch,
          el('button', { type: 'button', onclick: () => app.breakUpNow(object.index) }, 'Break it up')),
        facts(
          ['Above', live.place], ['Altitude', live.altitude], ['Speed', live.speed], ['Light', live.light],
          ['Orbit height', `${Math.round(object.perigeeKm).toLocaleString('en-GB')} to ${Math.round(object.apogeeKm).toLocaleString('en-GB')} km`],
          ['Tilt', `${object.inclination.toFixed(1)}°`],
          ['One orbit', `${object.periodMinutes.toFixed(1)} min`],
          ['Orbit measured', relative(object.epoch - Date.now() / 1000)],
        )),
      el('section', {}, el('div', { class: 'bar', role: 'tablist' }, ...tabs), body),
    );

    const openTab = (): void => {
      for (const tab of tabs) tab.setAttribute('aria-selected', String(tab.id === `tab-${this.tab}`));
      if (this.tab === 'passes') this.fillPasses(body, object);
      else void this.fillApproaches(body, object, signal);
    };
    this.tick = (now) => {
      const state = app.engine.state(object.index, now);
      live.place.textContent = state.valid ? latLon(state.latitude, state.longitude) : 'not known';
      live.altitude.textContent = state.valid ? distance(state.altitudeKm) : 'not known';
      live.speed.textContent = state.valid ? `${state.speed.toFixed(2)} km/s` : 'not known';
      live.light.textContent = state.valid ? (state.sunlit ? 'in sunlight' : 'in shadow') : 'not known';
      follow.textContent = app.scene.isFollowing ? 'Stop following' : 'Follow';
      watch.textContent = app.isWatched(object.catalogNumber) ? 'Remove from watchlist' : 'Add to watchlist';
    };
    this.tick(app.clock.now);
    openTab();
  }

  private fillPasses(body: HTMLElement, object: SpaceObject): void {
    const { app } = this;
    const { site } = app.settings;
    const start = app.clock.now;
    const passes = app.engine.passes(object.index, site, start, PASS_HOURS, MIN_ELEVATION);

    // An object that never sets has one "pass" as long as the whole search.
    const alwaysUp = passes.length === 1 && passes[0].set - passes[0].rise > (PASS_HOURS - 1) * 3600;
    let result: Node;
    if (alwaysUp) result = el('p', {}, `Always in your sky, ${Math.round(passes[0].peakElevation)}° above the horizon.`);
    else if (passes.length === 0) result = el('p', {}, 'No passes in the next three days.');
    else {
      result = passList(passes, (pass) => {
        app.showPass(object.index, pass);
      });
    }
    body.replaceChildren(
      el('div', { class: 'head' },
        el('p', { class: 'note' }, `Next three days from ${site.name}, at least ${MIN_ELEVATION}° up, in your local time.`),
        el('button', { type: 'button', onclick: () => this.editSite(body, object) }, 'Change place')),
      result,
    );
  }

  private editSite(body: HTMLElement, object: SpaceObject): void {
    const { app } = this;
    const { site } = app.settings;
    const latitude = el('input', { id: 'site-lat', type: 'number', step: 'any', min: -90, max: 90, required: true, value: site.latitude });
    const longitude = el('input', { id: 'site-lon', type: 'number', step: 'any', min: -180, max: 180, required: true, value: site.longitude });
    const message = el('p', { class: 'note', role: 'status' });
    const done = (name: string, lat: number, lon: number, altitudeM: number): void => {
      const next = { name, latitude: lat, longitude: lon, altitudeM };
      if (!isValidSite(next)) return;
      app.setSite(next);
      this.fillPasses(body, object);
    };
    const locate = el('button', {
      type: 'button',
      onclick: () => {
        message.textContent = 'Finding you…';
        navigator.geolocation.getCurrentPosition(
          ({ coords }) => done('your location', coords.latitude, coords.longitude, coords.altitude ?? 0),
          () => (message.textContent = 'Your browser did not share a location. Type it in instead.'),
          { timeout: 15000 },
        );
      },
    }, 'Use my location');
    body.replaceChildren(
      el('form', {
        onsubmit: (event) => {
          event.preventDefault();
          const lat = latitude.valueAsNumber;
          const lon = longitude.valueAsNumber;
          done(latLon(lat, lon), lat, lon, 0);
        },
      },
      el('label', { for: 'site-lat' }, 'Latitude', latitude),
      el('label', { for: 'site-lon' }, 'Longitude', longitude),
      el('div', { class: 'bar' },
        el('button', { type: 'submit' }, 'Save'),
        locate,
        el('button', { type: 'button', onclick: () => this.fillPasses(body, object) }, 'Cancel'))),
      message,
    );
  }

  private async fillApproaches(body: HTMLElement, object: SpaceObject, signal: AbortSignal): Promise<void> {
    const { app } = this;
    const progress = el('progress', { max: 1, value: 0, 'aria-label': 'Search progress' });
    body.replaceChildren(
      el('p', { class: 'note' }, `Checking against ${(app.objects.length - 1).toLocaleString('en-GB')} other objects…`),
      progress,
    );
    const now = app.clock.now;
    let found: Conjunction[];
    try {
      found = await app.pool.screen({
        primary: object.index, start: now, hours: ALERT_HOURS, km: OBJECT_SEARCH_KM, signal,
        onProgress: (fraction) => (progress.value = fraction),
      });
    } catch (error) {
      if (!signal.aborted) body.replaceChildren(el('p', { class: 'note' }, `The search failed: ${String(error)}`));
      return;
    }
    if (signal.aborted || this.tab !== 'approaches') return;
    const crossing = found.filter((c) => !c.coMoving).sort((a, b) => a.missKm - b.missKm);
    const together = found.filter((c) => c.coMoving);
    const options = { objects: app.objects, about: object.index, now, limit: 20, onSelect: (c: Conjunction) => app.selectConjunction(c) };
    body.replaceChildren(
      el('p', { class: 'note' }, `Within ${OBJECT_SEARCH_KM} km over the next three days, closest first.`),
      crossing.length > 0 ? approachList(crossing, options) : el('p', {}, 'Nothing comes that close.'),
      ...(together.length > 0 ? [el('h3', {}, 'Docked or flying alongside'), approachList(together, options)] : []),
      el('p', { class: 'note' }, ACCURACY_NOTE),
    );
  }

  showConjunction(c: Conjunction): void {
    const { app } = this;
    const [a, b] = [app.objectAt(c.first), app.objectAt(c.second)];
    const simulated = c.second >= app.objects.length;
    const separation = app.engine.separation(c.first, c.second, c.time - CHART_HALF_SPAN, 0.5, CHART_HALF_SPAN * 4 + 1);
    const chart = separationChart(separation, CHART_HALF_SPAN);
    const when = el('p');
    const probability = app.engine.maxCollisionProbability(c.missKm, COMBINED_RADIUS_KM);
    const name = (object: SpaceObject): HTMLElement =>
      el('button', { type: 'button', onclick: () => app.selectObject(object.index) }, el('h2', {}, object.name));

    this.show(
      el('section', {},
        el('div', { class: 'head' },
          el('div', { class: 'pair' }, name(a), name(b)),
          el('button', { type: 'button', onclick: () => app.clearSelection() }, 'Close')),
        el('div', {}, el('p', { class: 'figure' }, distance(c.missKm)), when),
        el('div', { class: 'bar' },
          el('button', { type: 'button', onclick: () => app.watchConjunction(c) }, 'Watch it happen'),
          !simulated && !c.coMoving &&
            el('button', { type: 'button', onclick: () => app.collide(c) }, 'What if they hit?')),
        chart.element,
        facts(
          ['Closest at', localTime(c.time)],
          ['In UTC', utcTime(c.time)],
          ['Passing speed', c.relativeSpeed >= 0.1
            ? `${c.relativeSpeed.toFixed(2)} km/s`
            : `${(c.relativeSpeed * 1000).toFixed(1)} m/s`],
          ['Collision chance', c.coMoving ? 'flying together' : `at most ${odds(probability)}`],
        ),
        simulated && el('p', { class: 'note' }, SIMULATION_NOTE),
        el('p', { class: 'note' },
          'The collision chance is the worst case over every possible position error, for objects 20 m across together. ',
          ACCURACY_NOTE)),
    );
    this.tick = (now) => {
      when.textContent = `apart, ${relative(c.time - now)}`;
      chart.setTime(now - c.time);
    };
    this.tick(app.clock.now);
  }
}
