// Finding places. Asks two OpenStreetMap search services, because each misses places the
// other knows and either can be busy. Also understands what Google Maps lets you copy:
// coordinates, full links and Plus Codes ("XHGV+2Q Bengaluru"), for places neither has.
const INDIA = { west: 68, south: 6, east: 98, north: 36 };
const inIndia = p => p && p.lat > INDIA.south && p.lat < INDIA.north && p.lon > INDIA.west && p.lon < INDIA.east;
const wait = ms => new Promise(r => setTimeout(r, ms));
export const plain = s => s.normalize('NFD').replace(/[\u0300-\u036f]/g, '').toLowerCase();
const words = s => plain(s).match(/[\p{L}\p{N}]+/gu) || [];

async function ask(url) {
  let reply;
  try { reply = await fetch(url, { signal: AbortSignal.timeout(8000) }); }
  catch { throw new Error(`The search service ${url.hostname} did not answer. Try again in a minute, or tap the place on the map.`); }
  if (!reply.ok) throw new Error('Search is busy, try again in a minute');
  return reply.json();
}

// ---------- Coordinates, links and Plus Codes ----------
const valid = (lat, lon) => Math.abs(lat) <= 90 && Math.abs(lon) <= 180;

export function readCoordinates(text) {
  let t = text;
  try { t = decodeURIComponent(text); } catch { /* not encoded */ }
  const N = '(-?\\d{1,3}\\.\\d+)';
  for (const pattern of [`!3d${N}!4d${N}`, `[?&](?:q|query|destination|daddr|ll)=(?:loc:)?${N},\\s*\\+?${N}`, `@${N},${N}`, `^\\(?${N}\\s*[,\\s]\\s*${N}\\)?$`]) {
    const m = t.trim().match(new RegExp(pattern));
    if (m && valid(+m[1], +m[2])) return { lat: +m[1], lon: +m[2] };
  }
  return null;
}

const CODE = '23456789CFGHJMPQRVWX';
// Middle of a full Plus Code such as 7J4VXHGV+2Q.
function decodePlus(code) {
  const c = code.replace('+', '');
  let lat = -90, lon = -180, size = 400, high, wide;
  for (let i = 0; i < Math.min(c.length, 10); i += 2) {
    size /= 20;
    lat += CODE.indexOf(c[i]) * size;
    lon += CODE.indexOf(c[i + 1]) * size;
  }
  high = wide = size;
  for (const ch of c.slice(10)) {
    high /= 5; wide /= 4;
    lat += Math.floor(CODE.indexOf(ch) / 4) * high;
    lon += CODE.indexOf(ch) % 4 * wide;
  }
  return { lat: lat + high / 2, lon: lon + wide / 2 };
}
function plusPrefix(p, length) {
  let lat = p.lat + 90, lon = p.lon + 180, size = 400, out = '';
  for (let i = 0; i < length; i += 2) {
    size /= 20;
    const a = Math.floor(lat / size), b = Math.floor(lon / size);
    out += CODE[a] + CODE[b];
    lat -= a * size; lon -= b * size;
  }
  return out;
}
export function findPlusCode(text) {
  const m = text.toUpperCase().match(new RegExp(`(?:^|\\s)([${CODE}]{4}|[${CODE}]{6}|[${CODE}]{8})\\+([${CODE}]{2,5})(?=$|[\\s,])`));
  return m && { code: m[1] + '+' + m[2], rest: text.slice(m.index + m[0].length).replace(/^[\s,]+/, '').trim() };
}
// A short code means "the nearest one to this town".
export function plusCodePlace(code, near) {
  const missing = 8 - code.indexOf('+');
  if (!missing) return decodePlus(code);
  const p = decodePlus(plusPrefix(near, missing) + code), cell = missing === 4 ? 1 : 20;
  for (const k of ['lat', 'lon']) {
    if (p[k] - near[k] > cell / 2) p[k] -= cell;
    else if (near[k] - p[k] > cell / 2) p[k] += cell;
  }
  return p;
}

// ---------- The two services ----------
async function photon(text, near) {
  const url = new URL('https://photon.komoot.io/api/');
  url.search = new URLSearchParams({ q: text, limit: 8, lang: 'en' });
  if (near) {  // rounded to about 1 km: enough to rank nearby places first
    url.searchParams.set('lat', near.lat.toFixed(2));
    url.searchParams.set('lon', near.lon.toFixed(2));
  }
  if (!near || inIndia(near)) url.searchParams.set('bbox', Object.values(INDIA).join());
  return (await ask(url)).features.map(f => {
    const p = f.properties, street = [p.housenumber, p.street].filter(Boolean).join(' ');
    const name = p.name || street || p.city || 'Unnamed place';
    const detail = [...new Set([street, p.district, p.city, p.county, p.state])].filter(x => x && x !== name).join(', ');
    return { name, detail, kind: p.osm_value, lon: f.geometry.coordinates[0], lat: f.geometry.coordinates[1] };
  });
}

let lastAsked = 0;  // Nominatim allows one request a second
async function nominatim(text, near) {
  const pause = lastAsked + 1100 - Date.now();
  lastAsked = Math.max(Date.now(), lastAsked + 1100);
  if (pause > 0) await wait(pause);
  const url = new URL('https://nominatim.openstreetmap.org/search');
  url.search = new URLSearchParams({ q: text, format: 'jsonv2', limit: 8, 'accept-language': 'en' });
  if (!near || inIndia(near)) url.searchParams.set('countrycodes', 'in');
  return (await ask(url)).map(r => {
    const parts = r.display_name.split(', '), name = r.name || parts[0];
    return { name, detail: parts.filter(x => x !== name && x !== 'India' && !/^\d{6}$/.test(x)).slice(0, 4).join(', '), kind: r.type, lat: +r.lat, lon: +r.lon };
  });
}

// ---------- Choosing the best ----------
const MINOR = /^(bus_stop|bicycle_rental|platform|parking|atm|police|information|crossing|traffic_signals|toilets|primary|secondary|tertiary|residential|service)$/;
const km = (a, b) => Math.hypot(a.lat - b.lat, (a.lon - b.lon) * Math.cos(a.lat * Math.PI / 180)) * 111;
// Spellings differ ("Kudremukh", "Kudremukha"), so a shared beginning is enough.
const same = (a, b) => a === b || (Math.min(a.length, b.length) >= 4 && (a.startsWith(b) || b.startsWith(a)));
// "Hills" or "temple" alone says little about which place is meant.
const COMMON = /^(hills?|betta|peak|fort|kote|lake|kere|falls|temple|beach|mall|road|house|hospital|station|park|hotel|showroom|nagar)$/;
const weight = w => COMMON.test(w) ? 0.3 : 1;
const total = list => list.reduce((sum, w) => sum + weight(w), 0);
const share = (want, have) => want.length ? total(want.filter(w => have.some(h => same(w, h)))) / total(want) : 0;

export function rank(text, places, near) {
  const want = words(text), kept = [];
  const scored = places.map((p, i) => {
    const name = words(p.name);
    return { p, score: 3 * (p.guess ? share(want, [...name, ...words(p.detail)]) : 1) + 1.5 * share(want, name) + share(name, want)
      - (MINOR.test(p.kind) && !want.includes('bus') ? 1 : 0) - i * 0.03 - (near ? Math.min(1.5, Math.log10(1 + km(p, near)) * 0.45) : 0) };
  }).sort((a, b) => b.score - a.score);
  for (const { p, score } of scored)
    if ((!p.guess || score > scored[0].score - 2.5) && !kept.some(k => km(k, p) < 0.3 && share(words(p.name), words(k.name)) > 0.6)) kept.push(p);
  return kept.slice(0, 10);
}
const complete = (text, places) => places.some(p => share(words(text), words(p.name + ' ' + p.detail)) === 1);

// Other ways to say it: local words for hill, fort and lake, then without that word or the last one.
const LOCAL = [[/\bhills?\b|\bpeak\b/i, 'betta'], [/\bfort\b/i, 'kote'], [/\blake\b/i, 'kere'], [/\bfalls?\b/i, 'jalapatha']];
export function otherWords(text) {
  const out = [];
  for (const [pattern, local] of LOCAL) if (pattern.test(text)) out.push(text.replace(pattern, local), text.replace(pattern, ' '));
  const w = text.split(/\s+/);
  if (w.length > 1) out.push(w.slice(1).join(' '), w.slice(0, -1).join(' '));
  return [...new Set(out.map(s => s.replace(/\s+/g, ' ').trim()))].filter(s => s.length > 2 && s !== text).slice(0, 3);
}

// One service is enough. Never guesses: a wrong town would mean a wrong destination.
async function findTown(name, near) {
  const town = (await nominatim(name, near).catch(() => []))[0] || (await photon(name, near).catch(() => []))[0];
  if (!town) throw new Error(`Could not look up "${name}". Check the spelling, or try again in a minute.`);
  return town;
}

export async function searchPlaces(text, near) {
  const point = readCoordinates(text);
  if (point) return [{ name: 'This spot', detail: `${point.lat.toFixed(5)}, ${point.lon.toFixed(5)}`, ...point }];
  if (/(maps\.app\.goo\.gl|goo\.gl\/maps|share\.google)/i.test(text))
    throw new Error('Short Google Maps links cannot be opened here. In Google Maps, copy the Plus Code (like XHGV+2Q Bengaluru) and paste that.');
  const plus = findPlusCode(text);
  if (plus) {
    let town = near;
    if (plus.code.indexOf('+') < 8 && plus.rest) town = await findTown(plus.rest, near);
    if (!town && plus.code.indexOf('+') < 8) throw new Error('Add the town after the Plus Code, like XHGV+2Q Bengaluru');
    return [{ name: plus.rest || plus.code, detail: 'Plus Code ' + plus.code, ...plusCodePlace(plus.code, town) }];
  }
  const replies = await Promise.allSettled([photon(text, near), nominatim(text, near)]);
  let places = replies.flatMap(r => r.value || []);
  if (!complete(text, places))
    for (const other of otherWords(text)) {
      const more = await nominatim(other, near).catch(() => []);
      places = places.concat(more.map(p => ({ ...p, guess: true })));
      if (complete(text, more)) break;
    }
  if (!places.length && replies.every(r => r.status === 'rejected')) throw replies[1].reason;
  return rank(text, places, near);
}
