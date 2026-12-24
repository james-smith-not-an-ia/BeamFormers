import { trackGlass } from './glass.js';
import { choice, control, element } from './controls.js';
import { change as changeLanguage, current as language, t } from './i18n.js';

const $ = id => document.getElementById(id);
const call = (name, ...values) => webFront.cppFunction(`bf.${name}`)(...values);
const quietly = promise => promise.catch(error => console.warn(error));

// ---------------------------------------------------------------- commands, paced

// While a value travels to C++, only the newest one waits behind it: a slider never leaves a queue.
const waiting = new Map(), travelling = new Set();
function send(key, name, ...values) {
  if (travelling.has(key)) { waiting.set(key, [name, values]); return; }
  travelling.add(key);
  quietly(call(name, ...values)).finally(() => {
    travelling.delete(key);
    const next = waiting.get(key);
    if (next) { waiting.delete(key); send(key, next[0], ...next[1]); }
  });
}

// ---------------------------------------------------------------- the page

let catalog, state, status = {}, controls = new Map(), group = 'Probe', modes, algorithms;

const icons = {
  home: '<path d="M4 11.5 12 4l8 7.5M6.5 10v9.5h11V10"/>',
  camera: '<path d="M4 8h3.5L9 5.5h6L16.5 8H20v11H4Z"/><circle cx="12" cy="13" r="3.4"/>',
  eye: '<path d="M2.5 12S6 5.5 12 5.5 21.5 12 21.5 12 18 18.5 12 18.5 2.5 12 2.5 12Z"/><circle cx="12" cy="12" r="2.8"/>',
  full: '<path d="M4 9V4h5M15 4h5v5M20 15v5h-5M9 20H4v-5"/>',
  help: '<circle cx="12" cy="12" r="8.5"/><path d="M9.7 9.6a2.4 2.4 0 1 1 3.4 2.5c-.8.4-1.1.9-1.1 1.7M12 16.6v.1"/>',
};
const abouts = [
  'Delay and sum: each element is delayed by the time of its echo, then all are summed. The reference.',
  'Delay, multiply and sum: the products of every pair of elements. Narrower main lobe, lower side lobes.',
  'Coherence factor: the sum is weighted by how much of the energy adds up in phase.',
  'Phase coherence factor: weighted by how much the phases of the elements agree, whatever their amplitudes.',
  'Short-lag spatial coherence: the image is the correlation between neighbouring elements, not the amplitude.',
];
const tones = ['#6fd0ff', '#b79bff', '#7df0c8', '#ffc27a', '#ff9fc4', '#9fb4ff'];
const spec = key => catalog.settings.find(setting => setting.key === key);
const value = key => state.values[key];

/// Changes a setting: the page first, then the engine.
function set(key, next) {
  state.values[key] = next;
  controls.get(key)?.set(next);
  send(key, 'set', key, next);
  showState();
}

function buildTools() {
  const button = (icon, label, action) => {
    const made = element('button', { title: t(label), 'aria-label': t(label), onclick: action });
    made.innerHTML = icons[icon] ? `<svg viewBox="0 0 24 24">${icons[icon]}</svg>` : '';
    return made;
  };
  const other = button('', 'Change language', () => { changeLanguage(); build(); });
  other.textContent = language() === 'fr' ? 'EN' : 'FR';
  $('tools').replaceChildren(button('home', 'Whole view', home), button('camera', 'Save a picture', save), button('eye', 'Hide the interface', hide),
    button('full', 'Full screen', () => quietly(call('fullscreen'))), button('help', 'Help', help), other);
}

function buildBar() {
  modes = choice(['2D', '3D', '3D + t'], index => {
    set('volume', index > 0 ? 1 : 0);
    // Time needs something that moves: a heart, if nothing does.
    if (index === 2 && value('phantom') < 3) set('phantom', 4);
    set('play', index === 2 ? 1 : 0);
  }, 'Dimensions');
  $('modes').replaceWith(Object.assign(modes.node, { id: 'modes' }));
  $('play').onclick = () => set('play', value('play') > 0.5 ? 0 : 1);
  algorithms = choice(spec('algorithm').options, index => set('algorithm', index), t('Beamformer'));
  $('algorithms').replaceWith(Object.assign(algorithms.node, { id: 'algorithms' }));
}

function buildGallery() {
  $('gallery').replaceChildren(...catalog.scenes.map((scene, index) => element('button', {
    role: 'tab', 'data-id': scene.id, title: t(scene.summary), style: `--tone:${tones[index % tones.length]}`, onclick: () => open(scene.id) },
    element('b', {}, t(scene.name)), element('span', {}, t(scene.summary)), element('em', {}, scene.volume ? (scene.play ? '3D + t' : '3D') : scene.play ? '2D + t' : '2D'))));
}

function buildInspector() {
  controls = new Map();
  const groups = Map.groupBy(catalog.settings.filter(setting => setting.group), setting => setting.group);
  $('tabs').replaceChildren(...[...groups.keys()].map(name => element('button', { role: 'tab', 'data-group': name, onclick: () => {
    group = name;
    showState();
    document.querySelector(`.group[data-group="${name}"]`).scrollIntoView({ block: 'start' });
  } }, t(name))));
  $('groups').replaceChildren(...[...groups].map(([name, specs]) => element('section', { class: 'group', 'data-group': name }, element('h3', {}, t(name)),
    ...specs.map(setting => {
      const made = control(setting, catalog, next => {
        state.values[setting.key] = next;
        send(setting.key, 'set', setting.key, next);
        showState();
      });
      controls.set(setting.key, made);
      return made.node;
    }))));
  // The tab follows what is read.
  const scroll = document.querySelector('.scroll');
  scroll.onscroll = () => {
    const top = scroll.getBoundingClientRect().top + 24;
    const seen = [...document.querySelectorAll('.group')].filter(section => section.getBoundingClientRect().top <= top).at(-1);
    if (seen && seen.dataset.group !== group) { group = seen.dataset.group; showTabs(); }
  };
}

function buildHud() {
  const stage = (id, label) => element('div', { id }, element('dt', {}, t(label)), element('span', { class: 'bar' }, element('i')), element('dd'));
  $('stages').replaceChildren(stage('simulate', 'Echoes'), stage('draft', 'Draft'), stage('refine', 'Image'), stage('view', 'View'));
  const fact = (id, label) => element('div', {}, element('dt', {}, t(label)), element('dd', { id }));
  $('facts').replaceChildren(fact('channels', 'Channels'), fact('samples', 'Samples'), fact('grid', 'Grid'), fact('lambda', 'Wavelength'), fact('delays', 'Delays'), fact('fps', 'Frames'));
  $('scopeLabel').textContent = t('Channel data');
}

function buildHelp() {
  const rows = [['Drag', 'move the plane, or turn the volume'], ['Wheel', 'zoom on the pointer'], ['Double click on a slider', 'back to its value in the scene'],
    ['Space', 'play or pause what moves'], ['B', 'next beamformer'], ['R · S · H · F', 'whole view, picture, hide, full screen'], ['PageUp · PageDown', 'next or previous scene']];
  $('help').replaceChildren(element('h2', {}, 'BeamFormers'), element('dl', {}, ...rows.flatMap(([keys, what]) => [element('dt', {}, t(keys)), element('dd', {}, t(what))])),
    element('p', {}, t('Echoes are simulated and images formed on the graphics device, from ideal wavefronts and single scattering.')));
}

function build() {
  buildTools();
  buildBar();
  buildGallery();
  buildInspector();
  buildHud();
  buildHelp();
  showState(true);
  drawn = '';
}

function showTabs() {
  for (const tab of $('tabs').children) tab.setAttribute('aria-selected', tab.dataset.group === group);
}

/// A setting is shown while the choice it depends on has one of the values it is for.
function wanted(setting) {
  if (!setting.when) return true;
  const [key, values] = setting.when.split('=');
  return values.split(',').map(Number).includes(Math.round(value(key)));
}

function showState(all = false) {
  if (all) for (const [key, made] of controls) made.set(value(key));
  for (const setting of catalog.settings) {
    const made = controls.get(setting.key);
    if (made) made.node.classList.toggle('away', !wanted(setting));
  }
  showTabs();
  const scene = catalog.scenes.find(entry => entry.id === state.scene) ?? catalog.scenes[0];
  $('name').textContent = t(scene.name);
  $('summary').textContent = t(scene.summary);
  for (const tile of $('gallery').children) tile.setAttribute('aria-selected', tile.dataset.id === state.scene);
  const playing = value('play') > 0.5, moving = value('phantom') >= 3;
  modes.set(value('volume') > 0.5 ? (playing && moving ? 2 : 1) : 0);
  algorithms.set(value('algorithm'));
  $('about').textContent = t(abouts[Math.round(value('algorithm'))]);
  const play = $('play');
  play.hidden = !moving;
  play.classList.toggle('on', playing && moving);
  play.title = t(playing ? 'Pause' : 'Play');
  play.innerHTML = playing ? '<svg class="solid" viewBox="0 0 24 24"><path d="M7 5h3.5v14H7zM13.5 5H17v14h-3.5z"/></svg>' : '<svg class="solid" viewBox="0 0 24 24"><path d="M8 5v14l11-7z"/></svg>';
  $('scope').hidden = value('scope') < 0.5;
  layout();
}

async function open(id) {
  if (!await call('open', id)) return;
  state = JSON.parse(await call('state'));
  showState(true);
  $('gallery').querySelector(`[data-id="${id}"]`)?.scrollIntoView({ inline: 'nearest', block: 'nearest' });
}

// ---------------------------------------------------------------- where the scene is

/// Tells the engine what the panels leave free, and where it draws the channel data.
function layout() {
  const ratio = devicePixelRatio, bare = document.body.classList.contains('bare');
  const box = id => $(id).getBoundingClientRect();
  if (bare) {
    send('insets', 'insets', 0, 0, 0, 0);
    send('scope', 'scope', 0, 0, 0, 0);
    return;
  }
  send('insets', 'insets', box('inspector').right * ratio, box('brand').bottom * ratio, (innerWidth - box('hud').left) * ratio, (innerHeight - box('dock').top) * ratio);
  const scope = box('scope'), visible = !$('scope').hidden && getComputedStyle($('scope')).display !== 'none';
  send('scope', 'scope', scope.x * ratio, scope.y * ratio, visible ? scope.width * ratio : 0, scope.height * ratio);
}
addEventListener('resize', layout);

const home = () => quietly(call('home'));
function hide() {
  document.body.classList.toggle('bare');
  layout();
}
function help() { $('help').hidden = !$('help').hidden; }
let fading;
function toast(text, time = 3500) {
  $('toast').textContent = text;
  $('toast').hidden = false;
  clearTimeout(fading);
  fading = setTimeout(() => { $('toast').hidden = true; }, time);
}
async function save() {
  try {
    toast(`${t('Picture saved:')} ${await call('save')}`, 5000);
  } catch (error) {
    toast(String(error.message ?? error), 6000);
  }
}

// ---------------------------------------------------------------- what the engine does

const number = (amount, digits = 0) => amount.toLocaleString(language(), { minimumFractionDigits: digits, maximumFractionDigits: digits });
function large(amount) {
  const units = ['', ' k', ' M', ' G'];
  let index = 0;
  while (amount >= 1000 && index < units.length - 1) { amount /= 1000; ++index; }
  return `${number(amount, amount < 10 && index > 0 ? 1 : 0)}${units[index]}`;
}

function showStage(id, ms, budget) {
  const row = $(id);
  row.querySelector('i').style.transform = `scaleX(${Math.min(1, Math.sqrt(ms / (budget * 8)))})`;
  row.querySelector('dd').textContent = ms <= 0 ? '–' : ms >= 1000 ? `${number(ms / 1000, 2)} s` : `${number(ms, 1)} ms`;
  row.classList.toggle('slow', ms > budget * 8);
}

function showRuler() {
  const perPixel = status.metresPerPixel * devicePixelRatio;  // millimetres per CSS pixel
  const flat = !status.volume && perPixel > 0;
  $('ruler').style.opacity = flat ? '' : 0;
  $('cursor').style.opacity = flat ? '' : 0;
  if (!flat) return;
  const wanted = perPixel * 110, power = 10 ** Math.floor(Math.log10(wanted));
  const length = [5, 2, 1].map(factor => factor * power).find(candidate => candidate <= wanted);
  $('ruler').querySelector('i').style.width = `${length / perPixel}px`;
  $('ruler').querySelector('span').textContent = `${number(length, length < 1 ? 1 : 0)} mm`;
  $('cursor').textContent = `x ${number(status.cursor[0], 1)} mm   z ${number(status.cursor[1], 1)} mm`;
}

let drawn = '';
async function watch() {
  try {
    const text = await call('status');
    if (text !== drawn) {
      drawn = text;
      const before = status;
      status = JSON.parse(text);
      showStage('simulate', status.simulate, 24);
      showStage('draft', status.beamform, 16);
      showStage('refine', status.playing ? 0 : status.refine, 28);
      showStage('view', status.view, 9);
      $('progress').style.transform = `scaleX(${status.progress})`;
      $('channels').textContent = `${status.elements} × ${status.transmits}`;
      $('samples').textContent = `${large(status.elements * status.transmits * status.samplesPerChannel)}`;
      $('grid').textContent = status.grid.filter(size => size > 1).join(' × ');
      $('lambda').textContent = `${number(status.wavelength, 2)} mm`;
      $('delays').textContent = `${large(status.rate)}/s`;
      $('fps').textContent = `${number(status.fps)} /s · ${Math.round(status.scale * 100)} %`;
      $('device').textContent = status.software ? `${status.device} · ${t('software rendering')}` : status.device;
      $('device').title = status.device;
      $('clock').textContent = status.playing ? `${number(status.time, 2)} s` : '';
      showRuler();
      if (status.error && status.error !== before.error) toast(status.error, 8000);
    }
  } catch (error) {
    console.warn(error);
  }
  setTimeout(watch, 100);
}

// ---------------------------------------------------------------- the keyboard

addEventListener('keydown', event => {
  if (event.key === 'F11') {
    event.preventDefault();
    if (!event.repeat) quietly(call('fullscreen'));
    return;
  }
  if (event.ctrlKey || event.altKey || event.metaKey) return;
  const next = by => {
    const index = catalog.scenes.findIndex(scene => scene.id === state.scene);
    open(catalog.scenes[(Math.max(index, 0) + by + catalog.scenes.length) % catalog.scenes.length].id);
  };
  const actions = {
    ' ': () => { if (value('phantom') >= 3) set('play', value('play') > 0.5 ? 0 : 1); },
    b: () => set('algorithm', (Math.round(value('algorithm')) + 1) % abouts.length),
    PageDown: () => next(1), PageUp: () => next(-1), r: home, s: save, h: hide, f: () => quietly(call('fullscreen')), '?': help,
    Escape: () => { if (!$('help').hidden) help(); else if (document.body.classList.contains('bare')) hide(); },
  };
  const action = actions[event.key.length === 1 ? event.key.toLowerCase() : event.key];
  if (!action || (event.target.tagName === 'INPUT' && event.key !== 'Escape' && event.key.length > 1)) return;
  event.preventDefault();
  action();
});
addEventListener('contextmenu', event => event.preventDefault());
$('gallery').addEventListener('wheel', event => { if (event.deltaY) $('gallery').scrollBy({ left: event.deltaY * 2, behavior: 'instant' }); }, { passive: true });

document.body.classList.add('waiting');
await webFront.ready;
[catalog, state] = (await Promise.all([call('catalog'), call('state')])).map(text => JSON.parse(text));
if (location.hash === '#bare') document.body.classList.add('bare');  // started with --no-ui
build();
trackGlass(list => send('panels', 'panels', list));
watch();
requestAnimationFrame(() => requestAnimationFrame(() => {
  document.body.classList.remove('waiting');
  layout();
  quietly(call('ready'));
}));
