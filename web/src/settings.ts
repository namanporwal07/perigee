import type { Site } from './engine/engine';

export interface NamedSite extends Site {
  name: string;
}

export interface Settings {
  site: NamedSite;
  /** Catalogue numbers, because indices change with every download. */
  watched: number[];
  alertKm: number;
}

const KEY = 'perigee.settings';

export const DEFAULTS: Settings = {
  site: { name: 'Imperial College London', latitude: 51.4988, longitude: -0.1749, altitudeM: 20 },
  watched: [25544, 48274, 20580], // ISS, Tiangong, Hubble
  alertKm: 5,
};

export function isValidSite(site: Partial<Site> | undefined): site is Site {
  return (
    site !== undefined &&
    Number.isFinite(site.latitude) && Math.abs(site.latitude!) <= 90 &&
    Number.isFinite(site.longitude) && Math.abs(site.longitude!) <= 180 &&
    Number.isFinite(site.altitudeM)
  );
}

/** Falls back to the default for anything missing or damaged. */
export function parseSettings(json: string | null): Settings {
  let stored: Partial<Settings> = {};
  try {
    stored = (JSON.parse(json ?? '{}') ?? {}) as Partial<Settings>;
  } catch {
    // Not JSON: use the defaults.
  }
  return {
    site: isValidSite(stored.site) ? { ...stored.site, name: String(stored.site.name) } : DEFAULTS.site,
    watched: Array.isArray(stored.watched) ? stored.watched.filter(Number.isInteger) : DEFAULTS.watched,
    alertKm: [1, 2, 5, 10].includes(stored.alertKm as number) ? stored.alertKm! : DEFAULTS.alertKm,
  };
}

export function loadSettings(): Settings {
  try {
    return parseSettings(localStorage.getItem(KEY));
  } catch {
    return DEFAULTS; // storage can be blocked
  }
}

export function saveSettings(settings: Settings): void {
  try {
    localStorage.setItem(KEY, JSON.stringify(settings));
  } catch {
    // The page still works, it just will not remember.
  }
}
