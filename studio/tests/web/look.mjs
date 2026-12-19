// A picture of a page's game after some steps: `look.mjs PAGE.html OUT.png [STEPS]...`, where STEPS is a number of steps to wait, +name
// to hold a key down, or -name to let it go. WEBGL=1: drawn with WebGL. TIME=1: says how long frames take.
// SOFT=1: without the graphics chip, slowly. Needs Chrome.
import { spawn } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const [file, out, ...steps] = process.argv.slice(2);
// TIME=1: how long frames take, in milliseconds: the game's step, then drawing until the graphics chip is done
const TIME = `(async () => {
  const steps = [], draws = [], queue = stage.renderer.backend.device?.queue, mid = (all) => { all.sort((a, b) => a - b); return [0.5, 0.99].map((part) => all[Math.floor(all.length * part)].toFixed(2)); };
  for (let i = 0; i < 360; i++) {
    const from = performance.now();
    game.step(1 / 60); stage.step(1 / 60);
    const stepped = performance.now();
    draw(); await queue?.onSubmittedWorkDone();
    if (i >= 60) steps.push(stepped - from), draws.push(performance.now() - stepped);
  }
  return 'step (middle, 99th of 100) ' + mid(steps) + ', drawing ' + mid(draws);
})()`;
const home = mkdtempSync(join(tmpdir(), 'look'));
const server = createServer((_, answer) => answer.writeHead(200, { 'content-type': 'text/html' }).end(readFileSync(file))).listen(0, '127.0.0.1');
await new Promise((on) => server.once('listening', on));

const chrome = spawn(process.env.CHROME ?? '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  ['--headless=new', '--remote-debugging-port=0', `--user-data-dir=${home}`, '--window-size=960,540', '--no-first-run', '--use-mock-keychain', ...(process.env.SOFT ? ['--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--use-webgpu-adapter=swiftshader', '--disable-gpu'] : ['--use-angle=metal']), 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'] });
try {
  const port = await new Promise((on) => {
    let said = '';
    chrome.stderr.on('data', (text) => { const found = /127\.0\.0\.1:(\d+)/.exec(said += text); if (found) on(found[1]); });
  });
  const page = (await (await fetch(`http://127.0.0.1:${port}/json`)).json()).find((one) => one.type === 'page');
  const line = new WebSocket(page.webSocketDebuggerUrl), waiting = new Map();
  await new Promise((on) => { line.onopen = on; });
  line.onmessage = ({ data }) => {
    const { id, result, error, method, params } = JSON.parse(data);
    if (method === 'Runtime.consoleAPICalled' && params.type === 'error') console.log(params.args.map((x) => x.value).join(' '));
    if (id) waiting.get(id)(result ?? error);
  };
  let last = 0;
  const call = (method, params = {}) => new Promise((on) => { waiting.set(++last, on); line.send(JSON.stringify({ id: last, method, params })); });
  const run = async (expression) => {
    const { result, exceptionDetails } = await call('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true });
    if (exceptionDetails) throw new Error(exceptionDetails.exception?.description ?? exceptionDetails.text);
    return result.value;
  };
  await call('Runtime.enable');
  await call('Page.enable');
  // the page's own clock stands still: only these steps are played
  // (three.js makes a frame's shadows once a frame by that clock, so it is told of each: draw())
  await call('Page.addScriptToEvaluateOnNewDocument', { source: 'window.requestAnimationFrame = () => 0; window.draw = () => { stage.renderer._nodes.nodeFrame.update(); stage.draw(); }' });
  await call('Emulation.setDeviceMetricsOverride', { width: 960, height: 540, deviceScaleFactor: 1, mobile: false });
  await call('Page.navigate', { url: `http://127.0.0.1:${server.address().port}/${process.env.WEBGL ? '#webgl' : ''}` });
  await run(`new Promise((on, no) => { const from = Date.now(); const look = () => globalThis.stage ? on() : Date.now() - from > 20000 ? no(new Error('the game did not start: ' + document.body.innerText)) : setTimeout(look, 50); look(); })`);
  for (const step of steps) {
    await run(step[0] === '+' ? `stage.input.press('${step.slice(1)}')` : step[0] === '-' ? `stage.input.release('${step.slice(1)}')`
      : `for (let i = 0; i < ${Number(step)}; i++) { game.step(1 / 60); stage.step(1 / 60); }`);
  }
  if (process.env.TIME) console.log(await run(TIME));
  console.log(await run(`draw(); JSON.stringify({ by: stage.drawnBy, ...stage.renderer.info.render })`));
  const { data } = await call('Page.captureScreenshot', { format: 'png' });
  writeFileSync(out, Buffer.from(data, 'base64'));
} finally {
  chrome.kill();
  await new Promise((on) => chrome.once('exit', on));
  server.close();
  rmSync(home, { recursive: true, force: true, maxRetries: 5 });
}
process.exit(0);
