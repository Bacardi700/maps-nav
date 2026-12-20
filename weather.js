// Current weather for the board, from Open-Meteo (open-meteo.com).
const SKY = [[0, 'clear'], [1, 'mostly clear'], [2, 'partly cloudy'], [3, 'cloudy'], [48, 'foggy'], [57, 'drizzle'], [67, 'rainy'], [77, 'snowy'], [82, 'showers'], [86, 'snowy'], [99, 'stormy']];
export const sky = code => SKY.find(([top]) => code <= top)?.[1] ?? 'unknown';

// What the board expects: weather, temperature, sky, when, and sunrise and sunset for its day and night looks.
export function weatherMessage({ temperature_2m: temp, weather_code: code }, sun, now = new Date()) {
  const when = now.toLocaleTimeString('en-US', { hour: 'numeric', minute: '2-digit' }) + ', ' + now.getDate() + ' ' + now.toLocaleDateString('en-US', { month: 'short' });
  const hours = [sun?.sunrise?.[0], sun?.sunset?.[0]].map(t => t?.slice(11, 16)).filter(Boolean);  // local times there
  return ['weather', Math.round(temp) || 0, sky(code), when, ...(hours.length === 2 ? [hours.join(' ')] : [])].join('\n').replace(/\u202f/g, ' ');
}

let last = null;
export async function getWeather(p) {
  if (last && Date.now() - last.at < 20 * 60000) return last.text;
  // rounded to about 10 km, which is plenty for weather
  const reply = await fetch(`https://api.open-meteo.com/v1/forecast?latitude=${p.lat.toFixed(1)}&longitude=${p.lon.toFixed(1)}&current=temperature_2m,weather_code&daily=sunrise,sunset&forecast_days=1&timezone=auto`, { signal: AbortSignal.timeout(10000) });
  if (!reply.ok) throw new Error('No weather');
  const { current, daily } = await reply.json();
  last = { at: Date.now(), text: weatherMessage(current, daily) };
  return last.text;
}
