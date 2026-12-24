// The controls of a setting, made from what the engine says of it: a slider, a switch, a choice. Each answers at once on
// the page, and tells the engine through `changed`.
import { current as language, t } from './i18n.js';

export function element(tag, attributes = {}, ...children) {
  const made = document.createElement(tag);
  for (const [key, value] of Object.entries(attributes)) {
    if (key.startsWith('on')) made.addEventListener(key.slice(2), value);
    else if (value !== undefined && value !== false) made.setAttribute(key, value === true ? '' : value);
  }
  made.append(...children);
  return made;
}

function decimals(spec) {
  if (spec.step >= 1) return 0;
  if (spec.step > 0) return Math.min(4, Math.ceil(-Math.log10(spec.step)));
  const span = spec.log ? spec.min : spec.max - spec.min;
  return span >= 200 ? 0 : span >= 20 ? 1 : span >= 2 ? 2 : 3;
}

export function shown(spec, value) {
  return value.toLocaleString(language(), { minimumFractionDigits: decimals(spec), maximumFractionDigits: decimals(spec) });
}

/// A choice among a few: every option is in sight.
export function choice(options, changed, label) {
  const box = element('div', { class: 'segmented', role: 'radiogroup', 'aria-label': label });
  const buttons = options.map((option, index) => element('button', { role: 'radio', onclick: () => { set(index); changed(index); } }, option));
  box.append(...buttons);
  const set = value => buttons.forEach((button, index) => button.setAttribute('aria-checked', index === Math.round(value)));
  return { node: box, set };
}

function slider(spec, changed) {
  const steps = 1000;
  // A logarithmic setting moves as much from 1 to 10 as from 10 to 100.
  const place = value => spec.log ? Math.log(value / spec.min) / Math.log(spec.max / spec.min) : (value - spec.min) / (spec.max - spec.min);
  const valueAt = at => {
    const value = spec.log ? spec.min * (spec.max / spec.min) ** at : spec.min + at * (spec.max - spec.min);
    return Math.min(spec.max, Math.max(spec.min, spec.step > 0 ? Math.round(value / spec.step) * spec.step : value));
  };
  const output = element('output');
  const unit = spec.unit ? element('small', {}, spec.unit) : '';
  const input = element('input', { type: 'range', min: 0, max: steps, step: 1, 'aria-label': t(spec.label) });
  const row = element('div', { class: 'row', 'data-key': spec.key }, element('div', { class: 'head' }, element('label', {}, t(spec.label)), output), input);
  let value = spec.initial, calm;
  const show = () => {
    output.replaceChildren(shown(spec, value), unit);
    input.style.setProperty('--at', `${place(value) * 100}%`);
  };
  const set = next => { value = next; input.value = Math.round(place(next) * steps); show(); };
  input.addEventListener('input', () => {
    value = valueAt(input.value / steps);
    show();
    row.classList.add('live');
    clearTimeout(calm);
    calm = setTimeout(() => row.classList.remove('live'), 500);
    changed(value);
  });
  input.addEventListener('dblclick', () => { set(spec.initial); changed(spec.initial); });
  input.addEventListener('wheel', event => {
    event.preventDefault();
    const next = valueAt(Math.min(1, Math.max(0, place(value) - Math.sign(event.deltaY) * (event.shiftKey ? 0.002 : 0.02))));
    if (next !== value) { set(next); changed(next); }
  }, { passive: false });
  set(value);
  return { node: row, set };
}

function toggle(spec, changed) {
  let on = false;
  const button = element('button', { class: 'switch', role: 'switch', onclick: () => { set(on ? 0 : 1); changed(on ? 1 : 0); } }, t(spec.label), element('i'));
  const set = value => { on = value > 0.5; button.setAttribute('aria-checked', on); };
  return { node: element('div', { class: 'row', 'data-key': spec.key }, button), set };
}

function palette(spec, palettes, changed) {
  const box = element('div', { class: 'swatches', role: 'radiogroup', 'aria-label': t(spec.label) });
  const buttons = palettes.map((entry, index) => element('button', {
    role: 'radio', title: t(entry.name), 'aria-label': t(entry.name), style: `background:linear-gradient(90deg, ${entry.colours.join()})`,
    onclick: () => { set(index); changed(index); } }));
  box.append(...buttons);
  const set = value => buttons.forEach((button, index) => button.setAttribute('aria-checked', index === Math.round(value)));
  return { node: element('div', { class: 'row', 'data-key': spec.key }, element('div', { class: 'head' }, element('label', {}, t(spec.label))), box), set };
}

/// The control of a setting. `set` shows a value without telling the engine.
export function control(spec, catalog, changed) {
  if (spec.key === 'map') return palette(spec, catalog.palettes, changed);
  if (spec.toggle) return toggle(spec, changed);
  if (spec.options.length > 0) {
    const made = choice(spec.options.map(t), changed, t(spec.label));
    return { node: element('div', { class: 'row', 'data-key': spec.key }, element('div', { class: 'head' }, element('label', {}, t(spec.label))), made.node), set: made.set };
  }
  return slider(spec, changed);
}
