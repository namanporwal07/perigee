import type { SpaceObject } from './engine/engine';

/**
 * Finds objects by name or catalogue number. Exact numbers come first, then
 * names that start with the query, then names that contain it.
 */
export function searchObjects(objects: readonly SpaceObject[], query: string, limit: number): SpaceObject[] {
  const q = query.trim().toUpperCase();
  if (!q) return [];
  const ranked: SpaceObject[][] = [[], [], []];
  for (const object of objects) {
    const name = object.name.toUpperCase();
    if (String(object.catalogNumber) === q) ranked[0].push(object);
    else if (name.startsWith(q)) ranked[1].push(object);
    else if (name.includes(q)) ranked[2].push(object);
  }
  return ranked.flat().slice(0, limit);
}
