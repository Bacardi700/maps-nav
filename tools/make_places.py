"""Makes places.txt from OpenStreetMap (Overpass JSON) files: make_places.py OUT FILE..."""
import json, math, re, sys
KINDS = [('tourism','attraction',3),('tourism','viewpoint',2.5),('tourism','museum',2.5),('tourism','zoo',3),('tourism','theme_park',3),
 ('historic','fort',3),('historic','castle',2.5),('historic','palace',3),('historic','monument',2),('historic','archaeological_site',1.5),('historic','ruins',1),('historic','city_gate',1),
 ('natural','peak',2.5),('natural','hill',2),('natural','beach',2.5),('natural','cave_entrance',1.5),('waterway','waterfall',3),('waterway','dam',2),
 ('shop','mall',3),('railway','station',3),('railway','halt',1),('aeroway','aerodrome',3),('amenity','bus_station',2.5),('amenity','university',2),('amenity','hospital',1.5),('amenity','college',1),
 ('leisure','stadium',2.5),('leisure','nature_reserve',2),('boundary','national_park',3),('boundary','protected_area',2),('amenity','place_of_worship',2.5),('natural','water',2),
 ('place','city',5),('place','town',3.5),('place','suburb',3),('place','quarter',2.5),('place','neighbourhood',2),('place','village',1.5),('highway','motorway_junction',1.5)]
names, rows, towns = [k[1] for k in KINDS], {}, []
latin = lambda s: s and re.search('[A-Za-z]{2}', s)
clean = lambda s: re.sub(r'\s+', ' ', s.replace('|', ' ')).strip()[:70]
for f in sys.argv[2:]:
    for e in json.load(open(f))['elements']:
        t, c = e.get('tags', {}), e.get('center', e)
        name = next((t[k] for k in ('name:en', 'name', 'int_name') if latin(t.get(k))), None)
        kind = next(((i, w) for i, (k, v, w) in enumerate(KINDS) if t.get(k) == v), None)
        if not name or not kind or 'lat' not in c: continue
        name = clean(name)
        other = next((clean(t[k]) for k in ('alt_name:en', 'alt_name', 'old_name', 'loc_name', 'name') if latin(t.get(k)) and clean(t[k]).lower() != name.lower()), '')
        p = (name, kind[0], c['lat'], c['lon'], kind[1] + (.7 if 'wikidata' in t or 'wikipedia' in t else 0), other)
        rows[e['type'], e['id']] = p
        if t.get('place') in ('city', 'town'): towns.append((c['lat'], c['lon'], name, t['place']))
grid = {}
for t in towns: grid.setdefault((int(t[0] * 2), int(t[1] * 2)), []).append(t)
def area(p):  # the nearest town; for a town, the nearest city
    kind = names[p[1]]
    if kind == 'city': return ''
    near = [t for r in (1, 3) for a in range(-r, r + 1) for b in range(-r, r + 1) for t in grid.get((int(p[2] * 2) + a, int(p[3] * 2) + b), [])
            if t[2] != p[0] and (kind != 'town' or t[3] == 'city')]
    return min(near, key=lambda t: math.hypot(t[0] - p[2], (t[1] - p[3]) * .97))[2] if near else ''
out, seen = [], set()
for p in sorted(rows.values(), key=lambda p: (-p[4], p[0])):
    k = (p[0].lower(), round(p[2], 2), round(p[3], 2))
    if k not in seen: seen.add(k); out.append((p, area(p)))
areas = sorted({a for _, a in out}); at = {a: i for i, a in enumerate(areas)}
with open(sys.argv[1], 'w') as f:
    f.write('|'.join(n.replace('_', ' ') for n in names) + '\t' + '|'.join(areas) + '\n')
    for p, a in out: f.write('\t'.join([p[0], str(p[1]), str(at[a]), f'{p[4]:g}', str(round(p[2] * 1e4)), str(round(p[3] * 1e4)), p[5]]).rstrip('\t') + '\n')
print(len(out), 'places,', len(areas), 'areas')
