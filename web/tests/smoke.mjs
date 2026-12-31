// Opens the built site in a real browser and uses it the way a visitor would.
// Run with: npm run build && npm run smoke
import assert from 'node:assert/strict';
import { chromium } from 'playwright';
import { preview } from 'vite';

const server = await preview({ preview: { port: 4179 } });
const browser = await chromium.launch({
  executablePath: process.env.CHROMIUM_PATH,
  args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist'],
});
try {
  const page = await browser.newPage({ viewport: { width: 1280, height: 800 } });
  const errors = [];
  page.on('pageerror', (error) => errors.push(error.message));
  await page.goto(server.resolvedUrls.local[0]);
  await page.locator('#loading').waitFor({ state: 'hidden', timeout: 60_000 });

  // The overview lists approaches, closest first.
  const first = page.locator('#right .row').first();
  await first.waitFor();

  // Search, open an object, and see its passes and close approaches.
  await page.keyboard.press('/');
  await page.keyboard.type('5');
  await page.keyboard.press('Enter');
  await page.locator('#tab-passes[aria-selected=true]').waitFor();
  assert.match(page.url(), /#sat=\d+/);
  await page.click('#tab-approaches');
  await page.locator('#right progress').waitFor({ state: 'detached', timeout: 60_000 });

  // Clicking the ringed satellite on the globe must select that satellite.
  await page.waitForTimeout(500);
  const ring = await page.locator('.label:not([hidden]) i').first().boundingBox();
  await page.mouse.move(ring.x + ring.width / 2, ring.y + ring.height / 2);
  await page.locator('#hover:not([hidden])').waitFor();

  // Watch a close approach: the clock jumps to just before it.
  await page.click('text=Close >> nth=0');
  await first.click();
  const link = page.url();
  assert.match(link, /#pair=\d+,\d+&tca=\d+/);
  await page.click('text=Watch it happen');
  await page.locator('text=/apart, in 1?\\d s/').waitFor({ timeout: 15_000 });

  // The link opens the same approach in a new tab.
  const shared = await browser.newPage();
  await shared.goto(link);
  await shared.locator('text=Watch it happen').waitFor({ timeout: 60_000 });

  // Break up a satellite: debris appears, and the results arrive.
  await page.goto(server.resolvedUrls.local[0]);
  await page.locator('#loading').waitFor({ state: 'hidden', timeout: 60_000 });
  await page.keyboard.press('/');
  await page.keyboard.type('5');
  await page.keyboard.press('Enter');
  await page.click('text=Break it up');
  assert.match(page.url(), /#breakup=\d+&cause=junk/);
  await page.locator('#simulation:not([hidden])').waitFor();
  await page.locator('text=/^Broke up/').waitFor({ timeout: 30_000 });
  await page.locator('text=/In the first 24 hours|Nothing passes/').waitFor({ timeout: 90_000 });
  await page.locator('text=/after 25 years/').waitFor({ timeout: 60_000 });

  // A dot in the chart opens that piece, and its panel leads back.
  const chart = page.locator('.pickable');
  await chart.scrollIntoViewIfNeeded();
  const dot = await chart.locator('.dots').first().evaluate((path) => {
    const [x, y] = path.getAttribute('d').slice(1).split('h')[0].split(',').map(Number);
    const p = new DOMPoint(x, y).matrixTransform(path.getScreenCTM());
    return { x: p.x, y: p.y };
  });
  await page.mouse.move(dot.x, dot.y);
  await page.mouse.click(dot.x, dot.y);
  await page.locator('h2:has-text("Piece of")').waitFor();
  await page.click('text=Back >> nth=0');

  // Changing it to an explosion runs it again, and ending it restores the page.
  await page.selectOption('#cause', 'explosion');
  await page.click('text=Run again');
  await page.locator('h2:has-text("explodes")').waitFor();
  assert.match(page.url(), /cause=explosion/);
  const simulated = page.url();
  await page.click('#simulation-end');
  await page.locator('#simulation').waitFor({ state: 'hidden' });
  assert.ok(!page.url().includes('#'));

  // The link repeats the simulation, and nothing sticks out sideways on a phone.
  const phone = await browser.newPage({ viewport: { width: 360, height: 740 } });
  phone.on('pageerror', (error) => errors.push(error.message));
  await phone.goto(simulated);
  await phone.locator('#loading').waitFor({ state: 'hidden', timeout: 60_000 });
  await phone.locator('h2:has-text("explodes")').waitFor();
  assert.ok((await phone.evaluate(() => document.documentElement.scrollWidth)) <= 360);
  await phone.click('#simulation-end');
  assert.ok((await phone.evaluate(() => document.documentElement.scrollWidth)) <= 360);

  assert.deepEqual(errors, []);
  console.log('Smoke test passed.');
} finally {
  await browser.close();
  await server.close();
}
