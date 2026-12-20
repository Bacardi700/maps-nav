// The map: your position, the route and the next turn. Uses Leaflet with
// OpenStreetMap images. Navigation keeps working if the map cannot load.
const LEAFLET = 'https://unpkg.com/leaflet@1.9.4/dist/leaflet';

function load(tag, props) {
  return new Promise((resolve, reject) => {
    const el = Object.assign(document.createElement(tag), props, { crossOrigin: '', onload: resolve, onerror: reject });
    document.head.append(el);
  });
}

export class MapView {
  // onPick({lat, lon}) is called when the map is tapped; onFollow(bool) when following starts or stops.
  constructor(element, onPick, onFollow) {
    this.element = element;
    this.onFollow = onFollow;
    this.following = true;
    this.ready = this.open(onPick).catch(() => { element.textContent = 'The map could not load. Directions still work.'; });
  }

  async open(onPick) {
    await Promise.all([
      load('link', { rel: 'stylesheet', href: LEAFLET + '.css', integrity: 'sha256-p4NxAoJBhIIN+hmNHrzRCf9tD/miZyoHS5obTRR9BMY=' }),
      load('script', { src: LEAFLET + '.js', integrity: 'sha256-20nQCchB9co0qIjJZRGuk2/Z9VM+kNiyxNV1lvTlZBo=' })]);
    const L = this.L = window.L;
    const map = L.map(this.element, { zoomControl: true }).setView([20.6, 79], 4);
    L.tileLayer('https://tile.openstreetmap.org/{z}/{x}/{y}.png', {
      maxZoom: 19, attribution: '© <a href="https://www.openstreetmap.org/copyright">OpenStreetMap</a>' }).addTo(map);
    map.on('dragstart', () => this.follow(false));
    map.on('click', e => onPick({ lat: e.latlng.lat, lon: e.latlng.lng }));
    new ResizeObserver(() => map.invalidateSize()).observe(this.element);
    this.map = map;
    if (this.last) this.position(this.last);
    if (this.path) this.route(this.path);
    if (this.target) this.destination(this.target);
  }

  follow(on) {
    this.following = on;
    this.onFollow(on);
    if (on && this.last) this.position(this.last, true);
  }

  position(p, zoom = false) {
    const first = !this.dot;
    this.last = p;
    if (!this.map) return;
    const at = [p.lat, p.lon];
    if (first) {
      this.circle = this.L.circle(at, { radius: 1, color: '#0a84ff', weight: 1, fillOpacity: 0.15, interactive: false }).addTo(this.map);
      this.dot = this.L.circleMarker(at, { radius: 9, color: '#fff', weight: 3, fillColor: '#0a84ff', fillOpacity: 1, interactive: false }).addTo(this.map);
    }
    this.circle.setLatLng(at).setRadius(p.accuracy || 1);
    this.dot.setLatLng(at).bringToFront();
    if (!this.following) return;
    if (first || zoom) this.map.setView(at, 17);
    else this.map.panTo(at, { animate: true, duration: 0.8, easeLinearity: 1 });
  }

  route(path) {
    this.path = path;
    this.line?.remove();
    this.line = null;
    if (!path) { this.turn(null); return; }
    if (!this.map) return;
    this.line = this.L.polyline(path.map(c => [c[1], c[0]]), { color: '#0a5fff', weight: 7, opacity: 0.75, interactive: false }).addTo(this.map);
    this.dot?.bringToFront();
  }

  mark(name, p, color) {
    this[name]?.remove();
    this[name] = p && this.map
      ? this.L.circleMarker([p.lat, p.lon], { radius: 10, color: '#fff', weight: 3, fillColor: color, fillOpacity: 1, interactive: false }).addTo(this.map)
      : null;
  }
  turn(p) { this.mark('turnMark', p, '#ff9f0a'); }
  destination(p) { this.target = p; this.mark('targetMark', p, '#1f9d3a'); }
}
