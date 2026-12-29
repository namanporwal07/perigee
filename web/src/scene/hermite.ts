/** Weights of a cubic Hermite segment, matching core/include/perigee/hermite.hpp. */
export type Weights = readonly [p0: number, v0: number, p1: number, v1: number];

/** `s` runs from 0 to 1 along a segment lasting `h` seconds. */
export function hermiteWeights(s: number, h: number): Weights {
  const s2 = s * s;
  const s3 = s2 * s;
  return [2 * s3 - 3 * s2 + 1, (s3 - 2 * s2 + s) * h, -2 * s3 + 3 * s2, (s3 - s2) * h];
}
