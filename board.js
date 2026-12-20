// Bluetooth link to the ESP32-C6. IDs must match APP_SVC and APP_CHR in maps_nav.ino.
const SERVICE = '6e1a0001-5c3b-4d8e-9a57-4d6170734e76';
const CHARACTERISTIC = '6e1a0002-5c3b-4d8e-9a57-4d6170734e76';

export class Board {
  constructor(onStatus) {
    this.onStatus = onStatus;  // (connected, text)
    this.device = this.target = this.waiting = null;
    this.writing = this.retrying = false;
  }

  async choose() {
    if (!navigator.bluetooth) throw new Error('Bluetooth needs the Bluefy browser. Open this page there.');
    const device = await navigator.bluetooth.requestDevice({
      filters: [{ services: [SERVICE] }, { name: 'MapsNav' }], optionalServices: [SERVICE] });
    if (device !== this.device) {
      this.device = device;
      device.addEventListener('gattserverdisconnected', () => { if (device === this.device) this.relink(); });
    }
    await this.link();
  }

  async link() {
    this.onStatus(false, 'Connecting');
    const server = await this.device.gatt.connect();
    const service = await server.getPrimaryService(SERVICE);
    this.target = await service.getCharacteristic(CHARACTERISTIC);
    this.onStatus(true, 'Board connected');
    this.flush();
  }

  async relink() {
    this.target = null;
    this.onStatus(false, 'Reconnecting');
    if (this.retrying) return;
    this.retrying = true;
    while (!this.target) {
      await new Promise(r => setTimeout(r, 2000));
      try { await this.link(); } catch { this.onStatus(false, 'Reconnecting'); }
    }
    this.retrying = false;
  }

  send(text) {
    this.waiting = new TextEncoder().encode(text);  // only the newest update matters
    this.flush();
  }

  async flush() {
    if (!this.target || this.writing || !this.waiting) return;
    const data = this.waiting, target = this.target;
    this.waiting = null;
    this.writing = true;
    try {
      if (target.writeValueWithResponse) await target.writeValueWithResponse(data);
      else await target.writeValue(data);
    } catch { /* a lost link is handled by relink; the next update replaces this one */ }
    this.writing = false;
    if (this.waiting) setTimeout(() => this.flush(), 20);
  }
}
