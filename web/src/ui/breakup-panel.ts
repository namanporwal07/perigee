import type { App } from '../app';
import type { BreakupPlan } from '../engine/engine';
import { about, distance, relative, size } from '../format';
import { DEBRIS_COLORS, isDebris, isRocket, MAX_MASS, mergeDocked, MIN_MASS, type Risk, RISK_HOURS, RISK_KM, type Simulation, SURVIVAL_YEARS } from '../simulation';
import { canChart, gabbardChart, survivalChart } from './debris-charts';
import { el } from './dom';

const SHOWN_RISKS = 10;
const CREWED = [25544, 48274]; // the International and Chinese space stations

export const SIMULATION_NOTE =
  'A simulation, not a forecast. The pieces are drawn at random from NASA’s standard break-up model, so the totals mean something but no single near miss does.';

/** The results of a simulated break-up. Returns the content and its refresh function. */
export function breakupPanel(app: App, sim: Simulation, signal: () => AbortSignal): { content: Node[]; tick: () => void } {
  const { plan, outcome, pieces } = sim;
  const name = app.objects[plan.target].name;
  const other = plan.cause === 'collision' ? app.objects[plan.other].name : undefined;
  const follow = el('button', { type: 'button', onclick: () => app.toggleFollow() });
  const when = el('p', { class: 'note' });

  const survivor = !outcome.targetDestroyed ? name : !outcome.otherDestroyed ? other : undefined;
  const damage = survivor &&
    `${survivor} is damaged but not destroyed. The impact carries ${about(outcome.energy)} J for each gram of it, and it takes about 40.`;

  const risks = el('div', { class: 'stack' });
  const progress = el('progress', { max: 1, value: sim.progress, 'aria-label': 'Search progress' });
  risks.append(el('p', { class: 'note' }, 'Checking every piece against every satellite…'), progress);
  const survival = el('div', { class: 'stack' }, el('p', { class: 'note' }, 'Working out how fast the air slows each piece…'));

  const content = [
    el('section', {},
      el('div', { class: 'head' },
        el('div', {}, el('h2', {}, title(plan, name, other)), when),
        el('button', { type: 'button', onclick: () => app.endSimulation() }, 'End')),
      el('div', {},
        el('p', { class: 'figure' }, pieces.length.toLocaleString('en-GB')),
        el('p', {}, `pieces bigger than ${size(outcome.minSize)}, and about ${about(outcome.countOver1cm)} over 1 cm that are too small to track`)),
      damage && el('p', {}, damage),
      other && el('p', { class: 'legend' }, ...[name, other].map((text, i) =>
        el('span', {}, el('span', { class: 'swatch', style: `background:${DEBRIS_COLORS[i]}` }), text))),
      el('div', { class: 'bar' },
        el('button', { type: 'button', onclick: () => app.replaySimulation() }, 'Watch again'),
        follow)),
    el('section', {}, el('h3', {}, 'Satellites at risk'), risks),
    el('section', {}, el('h3', {}, 'How long the debris stays up'), survival),
    ...(canChart(pieces)
      ? [el('section', {},
          el('h3', {}, 'Where the pieces go'),
          el('p', { class: 'note' }, 'Each piece is two dots. Every orbit still passes through the height where the break-up happened, which gives the X shape. The one in ten thrown furthest are left out.'),
          gabbardChart(pieces, (i) => app.selectObject(app.engine.size + i)))]
      : []),
    settingsForm(app, plan, name, other),
    el('p', { class: 'note' }, SIMULATION_NOTE),
  ];

  // The panel may have been closed by the time these arrive.
  const fill = async <T>(box: HTMLElement, result: Promise<T>, draw: (value: T) => Node[]): Promise<void> => {
    try {
      const value = await result;
      if (!signal().aborted) box.replaceChildren(...draw(value));
    } catch (error) {
      if (!signal().aborted) box.replaceChildren(el('p', { class: 'note' }, `This failed: ${String(error)}`));
    }
  };
  void fill(risks, sim.risks, (found) => riskList(app, found));
  void fill(survival, sim.lifetimes, (years) => [
    survivalChart(years, SURVIVAL_YEARS),
    el('p', { class: 'note' }, 'A rough guide. Of four real break-ups it was checked against, it matched two to within 9 percentage points. The debris of the other two came down faster than it predicts.'),
  ]);

  return {
    content,
    tick: () => {
      progress.value = sim.progress;
      const since = app.clock.now - plan.time;
      const [before, after] = outcome.targetDestroyed ? ['Breaks up', 'Broke up'] : ['Is hit', 'Was hit'];
      when.textContent = `${since < 0 ? before : after} ${relative(-since)}`;
      follow.textContent = app.scene.isFollowing ? 'Show the whole Earth' : 'Follow the debris';
    },
  };
}

function title(plan: BreakupPlan, name: string, other: string | undefined): string {
  if (plan.cause === 'explosion') return `${name} explodes`;
  return other ? `${name} and ${other} collide` : `${name} is hit by debris`;
}

function riskList(app: App, risks: readonly Risk[]): Node[] {
  const passes = risks.reduce((sum, r) => sum + r.passes, 0);
  const nameOf = (r: Risk): string => app.objects[r.index].name;
  const working = risks.filter((r) => !isDebris(nameOf(r)) && !isRocket(nameOf(r)));
  if (passes === 0) return [el('p', {}, `Nothing passes within ${RISK_KM} km of a tracked object in the first ${RISK_HOURS} hours.`)];

  const row = (r: Risk & { docked: number }): HTMLElement =>
    el('li', {},
      el('button', { class: 'row', type: 'button', onclick: () => app.selectConjunction(r.closest) },
        el('span', { class: 'row-main' }, el('span', { class: 'name' }, nameOf(r))),
        el('span', { class: 'row-value' }, `${r.passes} pass${r.passes === 1 ? '' : 'es'}`),
        el('span', { class: 'row-note' }, `closest ${distance(r.closest.missKm)}${r.docked > 0 ? `, and ${r.docked} docked with it` : ''}`)));
  const listed = mergeDocked(working);
  const crewed = listed.filter((r) => CREWED.includes(app.objects[r.index].catalogNumber));
  const rest = listed.filter((r) => !crewed.includes(r));
  const usual = app.dailyApproaches;

  return [
    el('p', {},
      `In the first ${RISK_HOURS} hours the debris passes within ${RISK_KM} km of `,
      el('strong', {}, `${working.length.toLocaleString('en-GB')} satellites`),
      ` and ${(risks.length - working.length).toLocaleString('en-GB')} pieces of existing junk, ${passes.toLocaleString('en-GB')} times in all.`,
      usual ? ` That is on top of the usual ${about(usual)} close passes a day between everything in orbit.` : ''),
    crewed.length > 0 && el('h4', {}, 'People on board'),
    crewed.length > 0 && el('ul', { class: 'rows' }, ...crewed.map(row)),
    rest.length > 0 && el('h4', {}, 'Most often in the way'),
    rest.length > 0 && el('ul', { class: 'rows' }, ...rest.slice(0, SHOWN_RISKS).map(row)),
  ].filter((node) => node !== false);
}

function settingsForm(app: App, plan: BreakupPlan, name: string, other: string | undefined): HTMLElement {
  const massField = (id: string, value: number): HTMLInputElement =>
    el('input', { id, type: 'number', step: 'any', min: MIN_MASS, max: MAX_MASS, required: true, value });
  const targetMass = massField('target-mass', plan.targetMass);
  const otherMass = massField('other-mass', plan.otherMass);
  const otherLabel = el('label', { for: 'other-mass' }, other ? `${other}, kg` : 'Debris that hits it, kg', otherMass);
  const cause = el('select', { id: 'cause' },
    el('option', { value: 'junk', selected: plan.cause === 'junk' }, 'Hit by debris at 10 km/s'),
    el('option', { value: 'explosion', selected: plan.cause === 'explosion' }, 'Explodes on its own'));
  const update = (): void => {
    const explodes = !other && cause.value === 'explosion';
    otherLabel.hidden = explodes;
    otherMass.disabled = explodes;
  };
  cause.addEventListener('change', update);
  update();

  const run = (seed: number): void => {
    app.simulate({
      ...plan,
      cause: other ? 'collision' : (cause.value as BreakupPlan['cause']),
      targetMass: targetMass.valueAsNumber,
      otherMass: otherMass.valueAsNumber,
      seed,
    });
  };
  return el('section', {},
    el('h3', {}, 'Change it'),
    el('form', {
      onsubmit: (event) => {
        event.preventDefault();
        run(plan.seed);
      },
    },
    other ? null : el('label', { for: 'cause', class: 'wide' }, 'What happens', cause),
    el('label', { for: 'target-mass' }, `${name}, kg`, targetMass),
    otherLabel,
    el('div', { class: 'bar' },
      el('button', { type: 'submit' }, 'Run again'),
      el('button', {
        type: 'button',
        onclick: (event) => {
          if ((event.target as HTMLButtonElement).form!.reportValidity()) run(plan.seed + 1);
        },
      }, 'New random pieces'))),
    el('p', { class: 'note' }, 'The masses are guesses, because the public catalogue does not list them.'));
}
