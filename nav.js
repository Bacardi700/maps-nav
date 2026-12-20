// Navigation logic: turns a route into instructions and measures the distance
// to the next one. No page, GPS or Bluetooth code here, so it can be tested alone.

// ---------- Route service (swap this function to use another provider) ----------
// Returns { path: [[lon, lat]...], turns: [{ at, text }], seconds }, "at" being metres along the path.
export async function fetchRoute(from, to, walking) {
  const url = `https://routing.openstreetmap.de/routed-${walking ? 'foot' : 'car'}/route/v1/driving/` +
    `${from.lon.toFixed(6)},${from.lat.toFixed(6)};${to.lon.toFixed(6)},${to.lat.toFixed(6)}` +
    '?overview=false&steps=true&geometries=geojson';
  const reply = await fetch(url, { signal: AbortSignal.timeout(15000) });
  if (!reply.ok) throw new Error(reply.status === 429 ? 'Route service is busy, try again soon' : 'No route found');
  const data = await reply.json();
  if (data.code !== 'Ok' || !data.routes?.length) throw new Error('No route found');
  return readRoute(data.routes[0]);
}

export async function searchPlaces(text, near) {
  const url = new URL('https://photon.komoot.io/api/');
  url.searchParams.set('q', text);
  url.searchParams.set('limit', '8');
  url.searchParams.set('lang', 'en');
  if (near) {  // rounded to about 1 km: enough to rank nearby places first
    url.searchParams.set('lat', near.lat.toFixed(2));
    url.searchParams.set('lon', near.lon.toFixed(2));
  }
  const reply = await fetch(url, { signal: AbortSignal.timeout(15000) });
  if (!reply.ok) throw new Error('Search is unavailable, try again soon');
  return (await reply.json()).features.map(f => {
    const p = f.properties;
    const street = [p.housenumber, p.street].filter(Boolean).join(' ');
    const name = p.name || street || p.city || 'Unnamed place';
    const detail = [...new Set([street, p.district, p.city, p.state])].filter(x => x && x !== name).join(', ');
    return { name, detail, lon: f.geometry.coordinates[0], lat: f.geometry.coordinates[1] };
  });
}

// ---------- Wording: must match what nav_parse.h on the board understands ----------
const ORDINAL = n => n + (n === 1 ? 'st' : n === 2 ? 'nd' : n === 3 ? 'rd' : 'th');

// The board's fonts are plain Latin. Names in other scripts are left out.
export function plainName(step) {
  for (const raw of [step.name, step.ref]) {
    const s = (raw || '').split(';')[0].normalize('NFD').replace(/[\u0300-\u036f]/g, '')
      .replace(/[\u2018\u2019]/g, "'").replace(/[^\x20-\x7e]/g, '').replace(/\s+/g, ' ').trim();
    if (/[a-z0-9]{2}/i.test(s)) return s.slice(0, 60);
  }
  return '';
}

export function instruction(step) {
  const { type, modifier = '', exit } = step.maneuver;
  const side = modifier.includes('left') ? 'left' : modifier.includes('right') ? 'right' : '';
  const name = plainName(step), onto = name ? ' onto ' + name : '';
  if (type === 'arrive') return 'Arrive at the destination';
  if (['depart', 'notification', 'exit roundabout', 'exit rotary'].includes(type)) return null;
  if (['roundabout', 'rotary', 'roundabout turn'].includes(type))
    return (exit ? `At the roundabout, take the ${ORDINAL(exit)} exit` : 'Enter the roundabout') + onto;
  if (modifier === 'uturn') return 'Make a U-turn' + onto;
  if (type === 'merge') return 'Merge' + onto;
  if (type === 'on ramp') return (side ? `Take the ramp on the ${side}` : 'Take the ramp') + onto;
  if (type === 'off ramp') return (side ? `Take the exit on the ${side}` : 'Take the exit') + onto;
  if (type === 'fork' && side) return `Keep ${side}` + onto;
  if (!side) return type === 'fork' || type === 'turn' ? 'Continue straight' + onto : null;  // only the name changes
  if (modifier.startsWith('sharp')) return `Sharp ${side}` + onto;
  if (modifier.startsWith('slight')) return `Slight ${side}` + onto;
  return `Turn ${side}` + onto;
}

// ---------- Geometry ----------
const K = 111194.9;
export function metresBetween(a, b) {
  return Math.hypot((b.lon - a.lon) * Math.cos((a.lat + b.lat) / 2 * Math.PI / 180), b.lat - a.lat) * K;
}

// In this service's data an instruction applies at the START of its step.
export function readRoute(route) {
  const path = [], turns = [];
  let length = 0;
  for (const step of route.legs.flatMap(l => l.steps)) {
    const text = instruction(step);
    const [lon, lat] = step.geometry.coordinates[0];
    if (text) turns.push({ at: length, text, lon, lat });
    for (const c of step.geometry.coordinates) {
      const last = path.at(-1);
      const d = last ? metresBetween({ lon: last[0], lat: last[1] }, { lon: c[0], lat: c[1] }) : 0;
      if (last && d < 0.05) continue;
      length += d;
      path.push(c);
    }
  }
  if (path.length < 2 || !turns.length) throw new Error('You are already there');
  turns.at(-1).at = length;
  return { path, turns, seconds: route.duration };
}

// ---------- Following the route ----------
export class Tracker {
  constructor(route) {
    this.turns = route.turns;
    this.seconds = route.seconds;
    this.origin = route.path[0];
    this.scale = Math.cos(this.origin[1] * Math.PI / 180);
    this.points = route.path.map(c => this.flat(c[0], c[1]));
    this.along = [0];
    for (let i = 1; i < this.points.length; i++) {
      const a = this.points[i - 1], b = this.points[i];
      this.along.push(this.along[i - 1] + Math.hypot(b.x - a.x, b.y - a.y));
    }
    this.length = this.along.at(-1);
    this.position = this.furthest = this.strays = this.speed = this.time = 0;
    this.shown = 0;
    this.onRoute = false;
  }

  flat(lon, lat) { return { x: (lon - this.origin[0]) * this.scale * K, y: (lat - this.origin[1]) * K }; }

  // With `expected`, places far from where we should be by now count as worse,
  // so paths that run close together are not mixed up.
  nearest(p, lo, hi, expected = null) {
    let best = null;
    for (let i = 1; i < this.points.length; i++) {
      if (this.along[i] < lo || this.along[i - 1] > hi) continue;
      const a = this.points[i - 1], b = this.points[i], dx = b.x - a.x, dy = b.y - a.y;
      const t = Math.max(0, Math.min(1, ((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy || 1)));
      const off = Math.hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
      const at = this.along[i - 1] + t * (this.along[i] - this.along[i - 1]);
      const score = off + (expected === null ? 0 : Math.abs(at - expected) * 0.3);
      if (!best || score < best.score) best = { at, off, score };
    }
    return best;
  }

  // A new GPS position. speed in m/s, or null if unknown; time in ms.
  fix({ lon, lat, accuracy, speed }, time) {
    const p = this.flat(lon, lat), allowed = Math.min(80, Math.max(35, accuracy * 1.5));
    // Look near the last position first, so a road used twice is not confused.
    const expected = this.position + this.speed * Math.min(5, (time - this.time) / 1000);
    let m = this.time ? this.nearest(p, this.position - 80, this.position + 250, expected) : null;
    if (!m || m.off > allowed) m = this.nearest(p, 0, this.length);
    this.onRoute = m.off <= allowed;
    if (!this.onRoute) {
      this.strays++;
      this.speed = 0;  // do not estimate movement along a road we are not on
    } else {
      const dt = (time - this.time) / 1000;
      const measured = this.time && dt > 0.2 && dt < 10 ? Math.max(0, (m.at - this.position) / dt) : 0;
      this.speed = Math.min(60, speed ?? measured);
      if (this.speed < 0.7) this.speed = 0;
      this.position = m.at;
      this.furthest = Math.max(this.furthest, m.at);
      this.strays = m.at < this.furthest - 80 ? this.strays + 1 : 0;  // going the wrong way
    }
    this.time = time;
    return { needsReroute: this.strays >= 4, arrived: this.onRoute && this.length - this.position < 25 };
  }

  // What to show now: between fixes, move on at the last known speed for up to 2 s.
  now(time) {
    const age = Math.max(0, Math.min(2, (time - this.time) / 1000));
    let at = Math.min(this.length, this.position + this.speed * age);
    if (at < this.shown && this.shown - at < 25) at = this.shown;  // hide small backward GPS corrections
    // Glide forward through GPS corrections instead of jumping.
    if (this.drawn && at > this.shown && at - this.shown < 40)
      at = Math.min(at, this.shown + (this.speed * 1.6 + 2) * Math.min(1, (time - this.drawn) / 1000));
    this.drawn = time;
    this.shown = at;
    let turn = this.turns.findIndex(t => t.at > at + 3);
    if (turn < 0) turn = this.turns.length - 1;
    const next = this.turns[turn];
    const left = Math.max(0, this.length - at);
    return { turn, at: next, text: next.text, metres: Math.max(0, next.at - at), left, seconds: this.seconds * left / this.length };
  }
}

// ---------- Text for the board ----------
export const distanceText = m => m >= 1000 ? (m / 1000).toFixed(1) + ' km' : Math.max(1, Math.round(m)) + ' m';

export function timeText(seconds) {
  const min = Math.max(1, Math.round(seconds / 60));
  return min < 60 ? min + ' min' : Math.floor(min / 60) + ' hr ' + min % 60 + ' min';
}

// Three lines: distance, instruction, trip summary.
export const boardText = s => [distanceText(s.metres), s.text, `Trip left: ${distanceText(s.left)}, ${timeText(s.seconds)}`].join('\n');
