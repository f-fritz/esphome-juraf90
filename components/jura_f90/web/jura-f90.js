// Jura F90 web page, built into the firmware with `jura_f90: web_page: true`.
//
// It reads entity states from ESPHome's /events stream and sends commands with
// POST /{domain}/{entity name}/{action}. The entity names below are the ones in
// example/jura-f90.yaml; if you rename entities there, rename them here too.
//
// The same page is served at /simple, where it shows a reduced view for everyday use:
// no hot water, steam or display text, and only coffee counters, with today's numbers.
// This is a simpler view, not access control: /simple users can still open /.

const N = {
  power: 'Power', // switch
  powerState: 'Power state',
  heated: 'Heated up',
  rinseNow: 'Rinse required now',
  rinseLater: 'Rinse due at power-off',
  water: 'Water low',
  beans: 'Refill beans',
  tray: 'Drip tray missing',
  size: 'Cup size', // select
  strength: 'Strength', // select
  groundsBrews: 'Grounds container brews',
  groundsPercent: 'Grounds container fill level',
  sinceCleaning: 'Brews since cleaning',
  single: 'Single cups',
  double: 'Double cups',
  small: 'Small cups',
  medium: 'Medium cups',
  large: 'Large cups',
  powder: 'Powder coffees',
  rinses: 'Rinses',
  cleanings: 'Cleanings',
  descalings: 'Descalings',
  displayText: 'Display text', // text
};

// ---------------------------------------------------------------- icons
const P = {
  cup: 'M4 8h13v5a6 6 0 0 1-6 6h-1a6 6 0 0 1-6-6V8zm13 2h1.5a2.5 2.5 0 0 1 0 5H17M7 3v2m4-2v2m4-2v2',
  power: 'M12 3v8m5.7-4.7a8 8 0 1 1-11.4 0',
  play: 'M8 5v14l11-7z',
  water: 'M12 3s6 6.5 6 11a6 6 0 0 1-12 0c0-4.5 6-11 6-11z',
  steam: 'M8 21c-2-2 2-4 0-6s2-4 0-6m4 12c-2-2 2-4 0-6s2-4 0-6m4 12c-2-2 2-4 0-6s2-4 0-6',
  spoon: 'M14 4a3.5 4.5 0 1 1-1 8.8L7 20l-2-2 7.2-6A4.5 3.5 0 0 1 14 4z',
  rinse: 'M20 12a8 8 0 1 1-2.3-5.7M20 4v5h-5',
  trash: 'M4 7h16M9 7V4h6v3m-8 0 1 13h8l1-13',
  heat: 'M12 3c1 4 5 5 5 10a5 5 0 0 1-10 0c0-2 1-3 2-4 0 2 1 3 2 3 0-3-1-5 1-9z',
  bean: 'M12 3c4 0 7 4 7 9s-3 9-7 9-7-4-7-9 3-9 7-9zm0 0c-2 4 2 8 0 18',
  tray: 'M3 14h18v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4zm4 0V9m10 5V9',
  text: 'M4 6h16M4 12h10M4 18h7',
  wifi: 'M2 9a15 15 0 0 1 20 0M5 13a10 10 0 0 1 14 0M8.5 16.5a5 5 0 0 1 7 0M12 20h.01',
};
const icon = (n) =>
  `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="${P[n]}"/></svg>`;
const cupIcon = icon('cup');

const SIMPLE = location.pathname === '/simple';

// ---------------------------------------------------------------- state
const states = {}; // "domain/name" -> {value, state}
const get = (domain, name) => states[`${domain}/${name}`];
const on = (name) => get('binary_sensor', name)?.value === true;
const num = (name) => {
  const v = get('sensor', name)?.value;
  return typeof v === 'number' && isFinite(v) ? v : null;
};
const fmt = (v) => (v === null ? '–' : v.toLocaleString('de-DE'));

async function send(domain, name, action, params, el) {
  const query = params ? `?${new URLSearchParams(params)}` : '';
  try {
    const r = await fetch(`/${domain}/${encodeURIComponent(name)}/${action}${query}`, { method: 'POST' });
    if (!r.ok) throw new Error(r.status);
    if (el) {
      el.classList.remove('sent');
      void el.offsetWidth;
      el.classList.add('sent');
    }
  } catch (e) {
    toast('Befehl nicht angekommen');
  }
}
const press = (name, el) => send('button', name, 'press', null, el);

let toastTimer;
function toast(msg) {
  const t = document.querySelector('.toast');
  t.textContent = msg;
  t.classList.add('show');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => t.classList.remove('show'), 2500);
}

// ---------------------------------------------------------------- page
const SIZES = [['Small', 'Klein', 0.75], ['Medium', 'Mittel', 0.9], ['Large', 'Groß', 1.05]];
const STRENGTHS = [['Mild', 'Mild', 1], ['Normal', 'Normal', 2], ['Strong', 'Stark', 3]];
const ACTIONS = [
  ['One cup', 'Eine Tasse', 'cup'],
  ['Two cups', 'Zwei Tassen', 'cup'],
  ['Hot water', 'Heißwasser', 'water', 'full'],
  ['Preheat steamer', 'Dampf', 'steam', 'full'],
  ['Powder coffee', 'Pulverkaffee', 'spoon'],
  ['Rinse', 'Spülen', 'rinse'],
].filter(([, , , only]) => !(SIMPLE && only === 'full'));
// Coffee counters on the simple page, each shown for today and in total.
const COFFEES = [
  ['total', 'Kaffees'],
  [N.single, 'Einzeln'],
  [N.double, 'Doppelt'],
  [N.powder, 'Pulver'],
  [N.small, 'Klein'],
  [N.medium, 'Mittel'],
  [N.large, 'Groß'],
];
const STATUS = [
  ['heated', 'heat', 'Temperatur'],
  ['water', 'water', 'Wassertank'],
  ['beans', 'bean', 'Bohnen'],
  ['tray', 'tray', 'Tropfschale'],
  ['rinse', 'rinse', 'Spülen'],
];

function build() {
  document.body.classList.toggle('simple', SIMPLE);
  const seg = (key, options) =>
    `<div class="seg" data-seg="${key}">${options
      .map(
        ([value, label, extra]) =>
          `<button data-option="${value}" aria-pressed="false">${
            key === 'size'
              ? `<span style="font-size:${extra}em;display:flex">${cupIcon}</span>`
              : `<span class="beans">${[1, 2, 3].map((i) => `<i class="${i <= extra ? 'f' : ''}"></i>`).join('')}</span>`
          }${label}</button>`,
      )
      .join('')}</div>`;

  document.body.insertAdjacentHTML(
    'beforeend',
    `<div class="app">
  <header class="top">
    <div class="brand">
      <div class="logo">${cupIcon}</div>
      <div><h1>Jura F90</h1><small class="conn"><span class="dot"></span><span data-conn>Verbinde …</span></small></div>
    </div>
    <div class="pill" data-pill></div>
    <button class="power" data-power aria-label="Ein/Aus">${icon('power')}</button>
  </header>

  <main class="grid">
    <section class="card brew">
      <h2>Kaffee zubereiten</h2>
      <p class="label">Tassengröße</p>
      ${seg('size', SIZES)}
      <p class="label">Stärke</p>
      ${seg('strength', STRENGTHS)}
      <button class="start" data-press="Start">${icon('play')}Bezug starten</button>
      <div class="tiles">${ACTIONS.map(
        ([name, label, ic]) => `<button class="tile" data-press="${name}">${icon(ic)}${label}</button>`,
      ).join('')}</div>
    </section>

    <div class="col">
      <section class="card">
        <h2>Zustand</h2>
        <div class="rows">${STATUS.map(
          ([key, ic, label]) =>
            `<div class="row">${icon(ic)}<span>${label}</span><b class="badge" data-status="${key}">–</b></div>`,
        ).join('')}</div>
      </section>

      <section class="card">
        <h2>Trester</h2>
        <div class="grounds">
          <div class="gauge" data-gauge>
            <svg viewBox="0 0 120 120"><circle class="track" cx="60" cy="60" r="52"/><circle class="bar" cx="60" cy="60" r="52"/></svg>
            <b><span><span data-grounds>–</span><small data-grounds-of></small></span></b>
          </div>
          <div>
            <p data-grounds-text>Noch kein Wert</p>
            <button class="btn" data-press="Show grounds level">${icon('trash')}Am Gerät anzeigen</button>
          </div>
        </div>
      </section>

      ${SIMPLE ? '' : `<section class="card">
        <h2>Text auf dem Display</h2>
        <form class="display" data-display>
          <input name="text" maxlength="64" placeholder="Guten Morgen!" autocomplete="off">
          <button class="btn primary">${icon('text')}Anzeigen</button>
          <button class="btn" type="button" data-press="Clear display">Zurücksetzen</button>
        </form>
      </section>`}
    </div>

    ${SIMPLE ? `<section class="card wide">
      <h2>Kaffees</h2>
      <div class="stats coffees">${COFFEES.map(
        ([key, label]) =>
          `<div class="stat${key === 'total' ? ' total' : ''}"><b data-today="${key}">–</b><span>${label} heute</span>
            <small>gesamt <span data-num="${key}">–</span></small></div>`,
      ).join('')}</div>
      <p class="hint">„Heute“ zählt dieser Browser selbst. Was seit dem letzten Öffnen der Seite
        bezogen wurde, zählt zu dem Tag, an dem die Seite wieder geöffnet wird.
        <button class="link" type="button" data-reset-today>Heute auf 0 setzen</button></p>
    </section>` : `<section class="card wide">
      <h2>Statistik</h2>
      <div class="stats">
        <div class="stat"><b data-num="total">–</b><span>Kaffees gesamt</span></div>
        <div class="stat"><b data-num="${N.sinceCleaning}">–</b><span>seit der Reinigung</span></div>
        <div class="stat"><b data-num="${N.rinses}">–</b><span>Spülungen</span></div>
        <div class="stat"><b data-num="${N.cleanings}">–</b><span>Reinigungen</span></div>
        <div class="stat"><b data-num="${N.descalings}">–</b><span>Entkalkungen</span></div>
      </div>
      <div class="split" data-split="sizes"></div>
      <div class="split" data-split="kinds"></div>
    </section>`}
  </main>
</div>
<div class="offline"><div>${icon('wifi')}<br>Keine Verbindung zur Maschine …</div></div>
<div class="toast"></div>`,
  );

  document.querySelectorAll('[data-press]').forEach((el) =>
    el.addEventListener('click', () => press(el.dataset.press, el)),
  );
  document.querySelectorAll('[data-seg] button').forEach((el) =>
    el.addEventListener('click', () => {
      const select = el.closest('[data-seg]').dataset.seg === 'size' ? N.size : N.strength;
      send('select', select, 'set', { option: el.dataset.option }, el);
    }),
  );
  document.querySelector('[data-reset-today]')?.addEventListener('click', () => {
    if (confirm('Die Zähler für heute auf 0 setzen?')) resetToday();
  });
  document.querySelector('[data-power]').addEventListener('click', (e) =>
    send('switch', N.power, on(N.powerState) ? 'turn_off' : 'turn_on', null, e.currentTarget),
  );
  document.querySelector('[data-display]')?.addEventListener('submit', (e) => {
    e.preventDefault();
    const input = e.currentTarget.text;
    if (input.value.trim()) send('text', N.displayText, 'set', { value: input.value.trim() }, input);
  });
}

// ---------------------------------------------------------------- render
const $ = (sel) => document.querySelector(sel);

function badge(key, text, kind) {
  const el = $(`[data-status="${key}"]`);
  el.textContent = text;
  el.className = `badge ${kind || ''}`;
}

function split(key, title, parts) {
  const total = parts.reduce((s, [, v]) => s + (v || 0), 0);
  const pct = (v) => (total ? ((v || 0) * 100) / total : 0);
  $(`[data-split="${key}"]`).innerHTML = `<p class="label">${title}</p>
    <div class="bars">${parts.map(([, v], i) => `<i class="c${i}" style="width:${pct(v)}%"></i>`).join('')}</div>
    <div class="legend">${parts
      .map(([label, v], i) => `<span><i class="c${i}"></i>${label} ${fmt(v)} · ${Math.round(pct(v))} %</span>`)
      .join('')}</div>`;
}

// Total coffees: every button counts separately (small, medium, large, the single and double
// shortcuts and powder), so the total is the sum of all six.
function coffeeCount(key) {
  if (key !== 'total') return num(key);
  return sum(TOTAL_PARTS.map(num));
}
const TOTAL_PARTS = [N.small, N.medium, N.large, N.single, N.double, N.powder];
// Only once every part is known: the counters arrive one by one after the page loads.
const sum = (parts) => (parts.every((v) => v !== null && v !== undefined) ? parts.reduce((s, v) => s + v, 0) : null);

// "Today" without a clock on the ESP: this browser remembers the counters it saw last
// (localStorage, never sent anywhere). On the first view of a new day, those become the
// day's starting point, so today = now - last values seen before today.
const TODAY_STORAGE = 'jura-f90-today';
function todayCounts() {
  const day = new Date().toLocaleDateString('sv'); // YYYY-MM-DD in local time
  let saved = {};
  try {
    saved = JSON.parse(localStorage.getItem(TODAY_STORAGE)) || {};
  } catch (e) {}
  if (saved.day !== day) saved = { day, base: { ...saved.last }, last: { ...saved.last } };
  const result = {};
  for (const key of TOTAL_PARTS) {
    const v = num(key);
    if (v === null) continue;
    // A counter can't go down; if it did (another machine, a reset), start over.
    if (!(key in saved.base) || v < saved.base[key]) saved.base[key] = v;
    saved.last[key] = v;
    result[key] = v - saved.base[key];
  }
  // The total is the sum of today's parts, never stored itself.
  const total = sum(TOTAL_PARTS.map((key) => result[key]));
  if (total !== null) result.total = total;
  delete saved.base.total;
  delete saved.last.total;
  try {
    localStorage.setItem(TODAY_STORAGE, JSON.stringify(saved));
  } catch (e) {}
  return result;
}

// Start today from the current counters, e.g. when the page wasn't open at the end of yesterday.
function resetToday() {
  const now = {};
  for (const key of TOTAL_PARTS) {
    const v = num(key);
    if (v !== null) now[key] = v;
  }
  const day = new Date().toLocaleDateString('sv');
  try {
    localStorage.setItem(TODAY_STORAGE, JSON.stringify({ day, base: now, last: { ...now } }));
  } catch (e) {}
  scheduleRender();
}

function render() {
  const powered = on(N.powerState);
  document.body.classList.toggle('off', !powered);
  $('[data-power]').classList.toggle('on', powered);

  // Status pill: the most important thing first
  const pill = $('[data-pill]');
  const brews = num(N.groundsBrews);
  const percent = num(N.groundsPercent);
  const capacity = percent ? Math.round((brews * 100) / percent) : 8;
  const groundsFull = brews !== null && brews >= capacity;
  const [text, kind, ic] = !powered
    ? ['Aus', '', 'power']
    : on(N.rinseNow)
      ? ['Bitte spülen', 'warn', 'rinse']
      : !on(N.heated)
        ? ['Heizt auf …', 'busy', 'heat']
        : on(N.water)
          ? ['Wasser füllen', 'warn', 'water']
          : on(N.tray)
            ? ['Schale fehlt', 'warn', 'tray']
            : on(N.beans)
              ? ['Bohnen füllen', 'warn', 'bean']
              : groundsFull
                ? ['Trester leeren', 'warn', 'trash']
                : ['Bereit', 'ok', 'cup'];
  pill.className = `pill ${kind}`;
  pill.innerHTML = `${icon(ic)}${text}`;

  // Selection
  for (const [key, name] of [['size', N.size], ['strength', N.strength]]) {
    const value = get('select', name)?.value;
    document.querySelectorAll(`[data-seg="${key}"] button`).forEach((b) =>
      b.setAttribute('aria-pressed', String(b.dataset.option === value)),
    );
  }

  // Status rows
  if (!powered) STATUS.forEach(([key]) => badge(key, 'aus'));
  else {
    on(N.heated) ? badge('heated', 'Aufgeheizt', 'ok') : badge('heated', 'Heizt auf');
    on(N.water) ? badge('water', 'Füllen', 'warn') : badge('water', 'OK', 'ok');
    on(N.beans) ? badge('beans', 'Füllen', 'warn') : badge('beans', 'OK', 'ok');
    on(N.tray) ? badge('tray', 'Fehlt', 'warn') : badge('tray', 'OK', 'ok');
    on(N.rinseNow)
      ? badge('rinse', 'Jetzt nötig', 'warn')
      : on(N.rinseLater)
        ? badge('rinse', 'Beim Ausschalten')
        : badge('rinse', 'OK', 'ok');
  }

  // Grounds gauge
  const ring = $('[data-gauge] .bar');
  const circumference = 2 * Math.PI * 52;
  const fill = brews === null ? 0 : Math.min(1, brews / capacity);
  ring.style.strokeDasharray = circumference;
  ring.style.strokeDashoffset = circumference * (1 - fill);
  $('[data-gauge]').classList.toggle('full', groundsFull);
  $('[data-grounds]').textContent = brews === null ? '–' : brews;
  $('[data-grounds-of]').textContent = `von ${capacity}`;
  $('[data-grounds-text]').textContent =
    brews === null
      ? 'Noch kein Wert'
      : groundsFull
        ? 'Voll: bitte leeren'
        : `Noch ${capacity - brews} ${capacity - brews === 1 ? 'Bezug' : 'Bezüge'} bis zum Leeren`;

  // Statistics
  document.querySelectorAll('[data-num]').forEach((el) => {
    el.textContent = fmt(coffeeCount(el.dataset.num));
  });
  if (SIMPLE) {
    const today = todayCounts();
    document.querySelectorAll('[data-today]').forEach((el) => {
      el.textContent = fmt(today[el.dataset.today] ?? null);
    });
    return;
  }
  split('sizes', 'Tassengrößen', [['Klein', num(N.small)], ['Mittel', num(N.medium)], ['Groß', num(N.large)]]);
  split('kinds', 'Bezüge', [['Einzeln', num(N.single)], ['Doppelt', num(N.double)], ['Pulver', num(N.powder)]]);
}

let pending = false;
function scheduleRender() {
  if (pending) return;
  pending = true;
  requestAnimationFrame(() => {
    pending = false;
    render();
  });
}

// ---------------------------------------------------------------- connection
function connect() {
  const events = new EventSource('/events');
  const setOnline = (online) => {
    document.body.classList.toggle('lost', !online);
    $('.conn').classList.toggle('online', online);
    $('[data-conn]').textContent = online ? 'Verbunden' : 'Getrennt';
  };
  events.addEventListener('open', () => setOnline(true));
  events.addEventListener('error', () => setOnline(false)); // EventSource reconnects by itself
  events.addEventListener('state', (e) => {
    const data = JSON.parse(e.data);
    states[data.id] = data;
    scheduleRender();
  });
}

build();
render();
connect();
