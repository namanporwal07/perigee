import type { SpaceObject } from './engine/engine';

export type GroupId = 'constellation' | 'high' | 'debris' | 'other';

export interface Group {
  id: GroupId;
  label: string;
  color: string;
}

/** Colours were checked for contrast and for colour-blind viewers. */
export const GROUPS: readonly Group[] = [
  { id: 'constellation', label: 'Internet constellations', color: '#338ced' },
  { id: 'high', label: 'High orbits (GPS, TV)', color: '#00a888' },
  { id: 'debris', label: 'Debris and rocket bodies', color: '#e76624' },
  { id: 'other', label: 'Other satellites', color: '#c9c7c1' },
];

/** Fleets whose operators keep their own satellites apart. */
const FLEETS = ['STARLINK', 'ONEWEB', 'KUIPER', 'QIANFAN', 'HULIANWANG', 'LEO-'];

/** The internet constellation an object belongs to, if any. */
export function fleetOf(name: string): string | undefined {
  // Fragments of a fleet's satellites are not under anyone's control.
  if (/\bDEB\b|R\/B/.test(name)) return undefined;
  return FLEETS.find((fleet) => name.startsWith(fleet));
}

export function groupOf(object: SpaceObject): GroupId {
  if (/\bDEB\b|R\/B/.test(object.name)) return 'debris';
  if (fleetOf(object.name)) return 'constellation';
  // Navigation satellites circle at about 19,000 to 24,000 km, and
  // geostationary ones at 35,786 km.
  if (object.perigeeKm > 18000) return 'high';
  return 'other';
}
