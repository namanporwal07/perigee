import '@fontsource/ibm-plex-sans/latin-400.css';
import '@fontsource/ibm-plex-sans/latin-500.css';
import '@fontsource/ibm-plex-sans/latin-600.css';
import '@fontsource/ibm-plex-sans-condensed/latin-500.css';
import './styles.css';
import { App } from './app';
import { loadCatalog, loadConjunctions } from './data';
import { Engine } from './engine/engine';
import { ScreeningPool } from './engine/screening';
import { groupOf, GROUPS } from './groups';
import { GlobeScene } from './scene/scene';
import { Keyframes } from './scene/keyframes';
import { byId } from './ui/dom';

async function main(): Promise<void> {
  const [{ text, info }, published] = await Promise.all([loadCatalog(), loadConjunctions()]);
  const engine = await Engine.create(text);
  const objects = engine.objects();
  const indexOf = new Map(objects.map((o) => [o.catalogNumber, o.index]));

  const propagation = new Worker(new URL('./engine/propagation.worker.ts', import.meta.url), { type: 'module' });
  const colors = new Map(GROUPS.map((g) => [g.id, g.color]));
  const scene = await GlobeScene.create(
    byId<HTMLCanvasElement>('globe'),
    engine,
    new Keyframes(propagation, text),
    (i) => colors.get(groupOf(objects[i]))!,
  );
  const app = new App(engine, objects, scene, ScreeningPool.withWebWorkers(text), indexOf, info, published);
  app.start();
  byId('loading').hidden = true;
}

main().catch((error: unknown) => {
  console.error(error);
  byId('loading').textContent = `Perigee could not start. ${error instanceof Error ? error.message : String(error)}`;
});
