const pad = (n: number): string => String(Math.floor(n)).padStart(2, '0');

const DAY_TIME = new Intl.DateTimeFormat('en-GB', {
  weekday: 'short', day: 'numeric', month: 'short', hour: '2-digit', minute: '2-digit', second: '2-digit',
});

/** Date and time in the viewer's own time zone. */
export function localTime(time: number): string {
  return DAY_TIME.format(new Date(time * 1000));
}

/** "2026-12-29 13:24:00" in UTC. */
export function utcTime(time: number): string {
  return new Date(time * 1000).toISOString().slice(0, 19).replace('T', ' ');
}

export function distance(km: number): string {
  if (km < 1) return `${Math.round(km * 1000)} m`;
  if (km < 100) return `${km.toFixed(2)} km`;
  return `${Math.round(km).toLocaleString('en-GB')} km`;
}

/** "in 3 h 12 min", or "5 min ago". */
export function relative(seconds: number): string {
  const s = Math.abs(seconds);
  let text: string;
  if (s < 60) text = `${Math.round(s)} s`;
  else if (s < 3600) text = `${Math.floor(s / 60)} min`;
  else if (s < 86400) text = `${Math.floor(s / 3600)} h ${Math.floor((s % 3600) / 60)} min`;
  else text = `${Math.floor(s / 86400)} d ${Math.floor((s % 86400) / 3600)} h`;
  return seconds >= 0 ? `in ${text}` : `${text} ago`;
}

export function duration(seconds: number): string {
  const s = Math.round(seconds);
  if (s >= 3600) return `${Math.floor(s / 3600)} h ${pad((s % 3600) / 60)} min`;
  return `${Math.floor(s / 60)} min ${pad(s % 60)} s`;
}

export function compass(degrees: number): string {
  const points = ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW'];
  return points[Math.round(degrees / 45) % 8];
}

/** "1 in 34,000". */
export function odds(probability: number): string {
  if (probability >= 0.5) return 'very likely';
  const n = 1 / probability;
  const digits = 10 ** Math.max(0, Math.floor(Math.log10(n)) - 1);
  return `1 in ${(Math.round(n / digits) * digits).toLocaleString('en-GB')}`;
}

export function latLon(latitude: number, longitude: number): string {
  const ns = latitude >= 0 ? 'N' : 'S';
  const ew = longitude >= 0 ? 'E' : 'W';
  return `${Math.abs(latitude).toFixed(2)}° ${ns}, ${Math.abs(longitude).toFixed(2)}° ${ew}`;
}

export function size(metres: number): string {
  return metres < 1 ? `${Math.round(metres * 100)} cm` : `${metres.toFixed(1)} m`;
}

export function mass(kg: number): string {
  if (kg < 1) return `${Math.max(1, Math.round(kg * 1000))} g`;
  return kg < 10 ? `${kg.toFixed(1)} kg` : `${Math.round(kg).toLocaleString('en-GB')} kg`;
}

/** Never rounds a few survivors down to "0%". */
export function percent(share: number): string {
  if (share > 0 && share < 0.01) return 'under 1%';
  if (share < 1 && share > 0.99) return 'over 99%';
  return `${Math.round(share * 100)}%`;
}

/** Two significant digits, for estimates: 243,447 becomes "240,000". */
export function about(value: number): string {
  return Number(value.toPrecision(2)).toLocaleString('en-GB');
}
