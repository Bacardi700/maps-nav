# Maps Nav

Turn-by-turn directions, music, calls and messages from an iPhone on a small ESP32-C6 screen, over Bluetooth.

**Web page:** https://bacardi700.github.io/maps-nav/ (open it in [Bluefy](https://apps.apple.com/app/bluefy-web-ble-browser/id1492822055), because Safari has no Web Bluetooth)

![Directions, roundabout, clock, music, message and arrival screens](docs/screens.png)

## What it does

- **Directions** with large arrows, distance, street name and trip time, counted down from GPS.
- **Music**: song, artist and album of whatever the iPhone is playing.
- **Alerts** for calls, Messages, WhatsApp, Outlook and Teams.
- **Clock and weather** the rest of the time. The digits roll when the minute changes.
- **Brighter in the daytime**, from sunrise to sunset. An optional light look for the day is in `display.h` (`LIGHT_BY_DAY`).

The screen picks what to show by itself: directions first, then music while it plays, then the clock. Calls and messages drop in on top, or use only the bottom row during a trip.

## What you need

- [Waveshare ESP32-C6-LCD-1.47](https://www.waveshare.com/wiki/ESP32-C6-LCD-1.47) (172x320, no touch). The firmware also has settings for the touch version, which have not been tested on one.
- An iPhone with the Bluefy browser.
- A USB-C cable and a computer, to install the firmware once.

## Install the firmware

1. In the Arduino IDE, install the **esp32** boards by Espressif (built with 3.3.0) and the library **Adafruit GFX** with its dependency Adafruit BusIO.
2. Open [`firmware/maps_nav/maps_nav.ino`](firmware/maps_nav/maps_nav.ino).
3. Choose the board **ESP32C6 Dev Module** and set **USB CDC On Boot: Enabled**.
4. Upload. If the board stays in download mode afterwards, unplug it and plug it in again.

Or with `arduino-cli`:

```bash
arduino-cli compile -b esp32:esp32:esp32c6:CDCOnBoot=cdc firmware/maps_nav
```
```bash
arduino-cli upload -b esp32:esp32:esp32c6:CDCOnBoot=cdc -p YOUR_PORT firmware/maps_nav
```

To be greeted by name, create `firmware/maps_nav/owner.h` containing `#define OWNER "Asha"`. Git ignores that file.

## Use it

1. On the iPhone, open **Settings > Bluetooth**, tap **MapsNav**, then accept pairing and notifications. Music, time and alerts work from here on.
2. Open the web page in Bluefy, allow location and tap **Connect board**.
3. Type a destination and pick a suggestion, or tap **Search online for more**. You can also paste a Google Maps Plus Code or coordinates, or tap the map.
4. Keep the page open with the screen on during the trip.

**Demo** runs a trip without moving. **BOOT** on the board dismisses an alert, or switches between clock and music.

## Good to know

- Set up your trip before you ride or drive, and follow the road, not the screen.
- Routes have no live traffic. Map data comes from OpenStreetMap, so some places are missing.
- Suggestions while typing cover South India only: towns, villages, neighbourhoods and many landmarks. The list is a 1.7 MB download. Online search finds more.
- The map services are free public servers and are sometimes busy.
- The screen is landscape with the USB cable on the left. To turn it over, change `turn` in `display.h` from `0xA0` to `0x60`.
- Sunrise and sunset come with the weather, when the web page is open. Until then daytime is 6:30 AM to 6:30 PM.
- If the chip goes above 62 °C, the screen dims until it has cooled.
- The screen fonts have Latin letters only.

## Privacy

- Message text is shown on the board's screen. It is not saved, printed or sent anywhere. Set `SHOW_MESSAGE_TEXT` to `false` in `alerts.h` to show only the app and sender.
- Directions read from map app notifications are kept in a log on the board, up to 200 KB. Send `clearlog` over USB serial to erase it.
- Searches, start and destination, and the map area you view go to Photon, Nominatim, FOSSGIS, OSRM and OpenStreetMap. Your area, rounded to about 10 km, goes to Open-Meteo for the weather.

## What is in here

| Path | Purpose |
| --- | --- |
| `index.html`, `app.js`, `style.css` | The web page |
| `board.js` | Bluetooth link to the board |
| `nav.js`, `map.js` | Route following and map |
| `search.js`, `suggest.js`, `places.txt` | Online search and suggestions |
| `weather.js` | Weather for the board |
| `firmware/maps_nav/` | Arduino firmware |
| `tools/` | Scripts that made `places.txt` and the screen fonts |

## Credits

- Map data and `places.txt`: © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), Open Database License.
- Screen font: Montserrat, SIL Open Font License ([licence](firmware/Montserrat-OFL.txt)).
- Map display: [Leaflet](https://leafletjs.com). Weather: [Open-Meteo](https://open-meteo.com).
