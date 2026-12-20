import { Board } from './board.js?v=2';
import { MapView } from './map.js?v=2';
import { Tracker, boardText, distanceText, fetchRoute, timeText } from './nav.js?v=4';
import { searchPlaces } from './search.js?v=4';

const $ = id => document.getElementById(id);
const note = text => { $('note').textContent = text; };
const DEMO_SPEED = { car: 12, foot: 1.4 };  // metres per second

const board = new Board((on, text) => {
  $('connect').textContent = text;
  $('connect').classList.toggle('on', on);
});
$('connect').onclick = async () => {
  try { note(''); await board.choose(); } catch (e) {
    $('connect').textContent = 'Connect board';
    if (e.name !== 'NotFoundError') note(e.message || String(e));  // NotFoundError: the list was closed
  }
};

// ---------- Map ----------
const map = new MapView($('map'), pickOnMap, on => { $('recenter').hidden = on; });
$('recenter').onclick = () => map.follow(true);

// Tapping the map offers that spot as a destination, for when search finds the wrong place.
function pickOnMap(p) {
  if (trip) return;
  map.destination(p);
  note('');
  showPlaces([{ ...p, name: 'Go to the spot I tapped', detail: `${p.lat.toFixed(5)}, ${p.lon.toFixed(5)}` }]);
}

function showPosition(p, demo) {
  map.position(p);
  $('where').textContent = demo ? 'Blue dot: simulated position (demo)' : `Blue dot: your position, accurate to about ${Math.round(p.accuracy)} m`;
}

// ---------- GPS ----------
let here = null, watch = null, hereWaiters = [], trip = null;

function startGps() {
  if (watch !== null) return;
  if (!navigator.geolocation) { note('This browser has no location support'); return; }
  watch = navigator.geolocation.watchPosition(({ coords: c }) => {
    here = { lat: c.latitude, lon: c.longitude, accuracy: c.accuracy, time: Date.now(),
             speed: Number.isFinite(c.speed) && c.speed >= 0 ? c.speed : null };
    if (here.accuracy < 100) hereWaiters.splice(0).forEach(w => w.resolve(here));
    if (!trip?.demo) showPosition(here);
    if (trip && !trip.demo) onFix(here);
  }, e => {
    const text = e.code === 1 ? 'Allow location for Bluefy in iPhone Settings' : 'Waiting for GPS';
    note(text);
    if (e.code === 1) {
      navigator.geolocation.clearWatch(watch);
      watch = null;
      hereWaiters.splice(0).forEach(w => w.reject(new Error(text)));
    }
  }, { enableHighAccuracy: true, maximumAge: 0, timeout: 30000 });
}

function currentPlace() {
  if (here && here.accuracy < 100 && Date.now() - here.time < 10000) return Promise.resolve(here);
  startGps();
  return new Promise((resolve, reject) => {
    hereWaiters.push({ resolve, reject });
    setTimeout(() => reject(new Error('No GPS position yet. Try again outdoors.')), 30000);
  });
}

// ---------- Search ----------
let searchId = 0;
$('search').onsubmit = async event => {
  event.preventDefault();
  const text = $('query').value.trim(), id = ++searchId;
  if (!text) return;
  $('query').blur();
  note('Searching');
  $('results').replaceChildren();
  startGps();
  try {
    const places = await searchPlaces(text, here);
    if (id !== searchId) return;
    note(places.length ? '' : 'Nothing found. Try the area or city, paste a Plus Code from Google Maps, or tap the map.');
    showPlaces(places);
  } catch (e) { if (id === searchId) note(readable(e)); }
};

function showPlaces(places) {
  $('results').replaceChildren(...places.map(place => {
      const li = document.createElement('li'), button = document.createElement('button');
      const detail = document.createElement('small');
      button.type = 'button';
      button.textContent = place.name;
      detail.textContent = [place.kind && !/^(yes|unclassified)$/.test(place.kind) ? place.kind.replace(/_/g, ' ') : '', place.detail].filter(Boolean).join(' · ');
      button.append(detail);
      button.onclick = () => startTrip(place);
      li.append(button);
      return li;
    }));
}

const readable = e => e.name === 'TimeoutError' || e instanceof TypeError ? 'No reply. Check your internet connection.' : e.message;

// ---------- Trip ----------
async function startTrip(place) {
  const mode = document.querySelector('input[name=mode]:checked').value;
  const mine = trip = { place, mode, demo: $('demo').checked, tracker: null, routing: false, lastRequest: 0, timers: [] };
  $('plan').hidden = true;
  $('trip').hidden = $('end').hidden = false;
  map.destination(place);
  map.follow(true);
  $('badge').hidden = !mine.demo;
  $('metres').textContent = '--';
  $('text').textContent = 'Finding your position';
  $('left').textContent = '';
  $('to').textContent = 'To ' + place.name;
  note('');
  keepScreenOn();
  try {
    const from = await currentPlace();
    if (trip !== mine) return;
    await route(mine, from);
    if (trip !== mine) return;
    if (mine.demo) runDemo(mine); else onFix(here);
    mine.timers.push(setInterval(() => draw(mine), 200));
  } catch (e) {
    if (trip === mine) { endTrip(); note(readable(e)); }
  }
}

async function route(t, from) {
  t.routing = true;
  t.lastRequest = Date.now();
  $('text').textContent = t.tracker ? 'Finding a new route' : 'Finding a route';
  if (t.tracker) board.send('\nFinding a new route\n');
  try {
    const found = await fetchRoute(from, t.place, t.mode === 'foot');
    t.route = found;
    t.tracker = new Tracker(found);
    t.turnShown = null;
    if (trip === t) map.route(found.path);
  } finally { t.routing = false; }
}

function onFix(fix) {
  const t = trip;
  if (!t?.tracker || t.arrived || fix.accuracy > 100) return;
  t.lastFix = Date.now();
  if (t.demo) showPosition(fix, true);
  const { needsReroute, arrived } = t.tracker.fix(fix, t.lastFix);
  if (arrived) {
    t.arrived = true;
    t.timers.forEach(clearInterval);
    $('metres').textContent = 'Arrived';
    $('text').textContent = t.place.name;
    $('left').textContent = '';
    board.send('\nYou have arrived\n');
  } else if (needsReroute && !t.demo && !t.routing && Date.now() - t.lastRequest > 15000) {
    route(t, fix).then(() => note(''), e => { if (trip === t) note('New route failed: ' + readable(e)); });
  }
}

function draw(t) {
  if (trip !== t || !t.tracker || t.arrived || t.routing) return;
  // Phones report less often when standing still, so allow longer then.
  const age = Date.now() - t.lastFix, limit = t.tracker.speed ? 8000 : 45000;
  if (age > limit) {  // stop sending: the board clears itself after 15 s
    $('metres').textContent = '--';
    note('GPS signal lost');
    t.lost = true;
    return;
  }
  if (t.lost) { t.lost = false; note(''); }
  const s = t.tracker.now(Date.now());
  if (t.turnShown !== s.at) map.turn(t.turnShown = s.at);
  $('metres').textContent = distanceText(s.metres);
  $('text').textContent = s.text;
  $('left').textContent = `Trip left: ${distanceText(s.left)}, ${timeText(s.seconds)}`;
  // Send changes at once, and repeat every 4 s so the board knows we are still here.
  const message = boardText(s);
  if (message !== t.sent || Date.now() - t.sentAt > 4000) {
    board.send(message);
    t.sent = message;
    t.sentAt = Date.now();
  }
}

// Feeds made-up GPS positions along the real route, once a second like a phone.
function runDemo(t) {
  const speed = DEMO_SPEED[t.mode], { along, length } = t.tracker, path = t.route.path, start = Date.now();
  const tick = () => {
    const d = Math.min(length, (Date.now() - start) / 1000 * speed);
    const i = Math.max(1, along.findIndex(a => a >= d)), f = (d - along[i - 1]) / (along[i] - along[i - 1] || 1);
    onFix({ lon: path[i - 1][0] + (path[i][0] - path[i - 1][0]) * f, lat: path[i - 1][1] + (path[i][1] - path[i - 1][1]) * f,
            accuracy: 5, speed });
  };
  t.timers.push(setInterval(tick, 1000));
  tick();
}

function endTrip() {
  trip?.timers.forEach(clearInterval);
  trip = null;
  board.send('');  // clears the board
  $('trip').hidden = $('end').hidden = true;
  map.route(null);
  map.destination(null);
  map.follow(true);
  if (here) showPosition(here);
  $('plan').hidden = false;
  note('');
}
$('end').onclick = endTrip;

// ---------- Screen ----------
async function keepScreenOn() {
  try { await navigator.wakeLock.request('screen'); }
  catch { note('Set Auto-Lock to Never in iPhone Settings > Display, or the screen may turn off.'); }
}
document.addEventListener('visibilitychange', () => { if (trip && document.visibilityState === 'visible') keepScreenOn(); });

startGps();  // so the map shows where you are straight away
