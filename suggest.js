// Suggestions while typing, from a list of South India places kept with this page (places.txt,
// made by tools/make_places.py). Nothing typed leaves the phone until Search is pressed.
import { plain } from './search.js?v=5';

let list = null, loading = null;
export function loadPlaces() {
  loading ??= fetch('places.txt?v=5').then(r => { if (!r.ok) throw new Error(r.status); return r.text(); }).then(readPlaces)
    .catch(() => { loading = null; });  // tries again on the next letter
  return loading;
}

// First line: kinds, then areas. Others: name, kind, area, weight, lat, lon (in 1/10000 degrees), other name.
export function readPlaces(text) {
  const [head, ...rows] = text.trimEnd().split('\n'), [kinds, areas] = head.split('\t').map(s => s.split('|'));
  list = rows.map(row => {
    const [name, kind, area, weight, lat, lon, other] = row.split('\t');
    const p = { name, kind: kinds[kind], detail: areas[area], weight: +weight, lat: lat / 1e4, lon: lon / 1e4, other };
    p.key = ' ' + tidy(name) + (other ? ' ' + tidy(other) : '');  // words start after a space
    p.where = ' ' + tidy(p.detail);
    return p;
  });
  return list.length;
}

// Same key for common spelling differences: Shivagange / Sivaganga, Mysooru / Mysuru.
const RENAMED = { bangalore: 'bengaluru', mysore: 'mysuru', mangalore: 'mangaluru', hubli: 'huballi', belgaum: 'belagavi', shimoga: 'shivamogga', hospet: 'hosapete',
  tumkur: 'tumakuru', chikmagalur: 'chikkamagaluru', coorg: 'madikeri', madras: 'chennai', pondicherry: 'puducherry', trichy: 'tiruchirappalli', ooty: 'udhagamandalam',
  alleppey: 'alappuzha', cochin: 'kochi', calicut: 'kozhikode', trivandrum: 'thiruvananthapuram', quilon: 'kollam', vizag: 'visakhapatnam' };
const tidy = s => plain(s).replace(/[a-z]+/g, w => RENAMED[w] || w).replace(/[^\p{L}\p{N}]+/gu, ' ').trim()
  .replace(/([a-z])\1+/g, '$1').replace(/([bcdgjkpst])h/g, '$1').replace(/w/g, 'v').replace(/z/g, 's');

const km = (a, b) => Math.hypot(a.lat - b.lat, (a.lon - b.lon) * Math.cos(a.lat * Math.PI / 180)) * 111;

export function suggest(text, near, limit = 6) {
  const typed = tidy(text), want = typed.split(' ');
  if (!list || typed.length < 2) return [];
  const found = [];
  for (const p of list) {
    let inName = 0, ok = true;
    for (const w of want) {
      if (p.key.includes(' ' + w)) inName++;
      else if (!p.where.includes(' ' + w)) { ok = false; break; }
    }
    if (!ok || !inName) continue;
    const begins = p.key.startsWith(' ' + typed) ? 2 : 0, whole = (p.key + ' ').startsWith(' ' + typed + ' ') ? 1 : 0;
    found.push({ p, score: p.weight + begins + whole + inName / want.length * 2 - (near ? Math.log10(1 + km(p, near)) * 1.2 : 0) });
  }
  found.sort((a, b) => b.score - a.score);
  const out = [];
  for (const { p } of found) {
    if (!out.some(q => q.name === p.name && km(p, q) < 2)) out.push(p);
    if (out.length === limit) break;
  }
  return out;
}
