# How Perigee works

## 1. Predicting an orbit: SGP4

Tracking stations publish each object's orbit as a handful of numbers: size, shape, tilt, and where the object was on it at one moment. For a lone satellite round a perfectly round planet, that would be enough. In reality:

- The Earth bulges at the equator, which slowly turns the orbit.
- Thin air drags on low satellites, so they sink and speed up.
- For high orbits, the Moon and Sun pull too, and geostationary satellites are nudged by lumps in the Earth's gravity.

SGP4 has formulas for all of these. It jumps straight to any time instead of stepping there, which is why it is fast: about 3.5 million predictions a second on one core.

The published numbers are *mean* elements, fitted using SGP4 itself. They only make sense when fed back into SGP4 with the same 1972 gravity constants. A more accurate simulator would give worse answers.

**A design choice.** The reference code saves part of its state between calls to speed up resonant orbits. Here `propagate` is `const` and restarts that integration each time. It costs a few extra steps for a small share of objects, and in return one satellite can be used from many threads safely.

**Input format.** The traditional TLE format has five digits for the catalogue number. Those ran out in July 2026, so newer objects are only published in the CSV form of the OMM standard. Perigee reads both.

## 2. Filling in between: Hermite curves

SGP4 gives position *and* velocity. A cubic has four coefficients, so there is exactly one that matches both at each end of an interval. For a step `h` its error is at most

$$\frac{h^4}{384}\,\max\left|\frac{d^4 r}{dt^4}\right|$$

For a low orbit, the fourth derivative is about ω⁴r, with ω ≈ 0.0011 rad/s and r ≈ 7000 km. With `h` = 60 s that comes to roughly 0.4 m. The measured worst case is 12 m, because SGP4's velocity is not exactly the slope of its position.

On the website a worker sends two sets of states a minute apart to the graphics card, and the vertex shader blends them (`web/src/scene/satellites.ts`). The main thread does no work per satellite per frame.

## 3. Finding close approaches

20,000 objects make 197 million pairs. Two satellites meeting head-on close at 15 km/s and are within 5 km of each other for well under a second, so checking pairs at fixed times would need tiny steps. The search has three stages (`core/src/conjunction.cpp`).

**Grid.** Time is cut into 10 s steps. Two objects cannot close faster than `v = 2 × (fastest speed now)`, so if they come within 5 km at any time within half a step, they must be within `R = 5 + v × 5 s` of each other at its middle. Space is divided into cubes of side `R`. Any such pair is then in the same cube or two touching ones, and only those are compared. Space is mostly empty, so cubes are kept in a hash table, rebuilt at each step by counting sort.

**Straight line.** For each nearby pair, pretend that both move in straight lines for the step. With separation `d` and relative velocity `u`, the closest moment is at `t = −d·u / |u|²`. This is accurate because two objects that close feel almost the same gravity. A pair is dropped if `t` falls outside the step, since the next step will deal with it, or if the miss distance is over 5 km plus a 250 m margin.

**Refine.** For the survivors, Brent's method finds the minimum distance using full SGP4.

Every shortcut errs towards keeping a pair, so nothing should be missed. The tests check that against a separate brute-force search with one-second steps.

**Flying together.** Docked spacecraft never have a clear "closest moment". Pairs moving at under 10 m/s relative to each other are recorded once, and kept apart from real crossings.

### One object against the rest

For the watchlist there is a quicker way (`screen_one`). If two objects are 9,000 km apart and can close at 15 km/s at most, nothing can happen for 600 s, so skip ahead 600 s and look again. The skips get shorter as they get closer. This is the same idea as sphere tracing in computer graphics.

### Parallelism

Slices of time are independent. The command line tool hands half-hour slices to threads, and the browser hands them to Web Workers. Sharing memory between workers would need special HTTP headers that GitHub Pages cannot send, so each worker has its own copy of the catalogue (about 3 MB).

## 4. How likely is a collision?

That depends on how uncertain the positions are, and public data does not say. Assume the error is a circular Gaussian of width σ in the plane of the encounter. For two objects of combined radius `R` that miss by `d`, with `R` much smaller than σ,

$$P(\sigma) \approx \frac{R^2}{2\sigma^2}\,e^{-d^2/2\sigma^2}$$

A small σ makes a hit unlikely because they clearly miss. A large σ makes it unlikely because they could be anywhere. In between there is a maximum, at σ = d/√2, of

$$P_{\max} = \frac{1}{e}\left(\frac{R}{d}\right)^2$$

This is what the site shows, with R = 10 m.

## 5. Passes over your head

Elevation above the horizon is sampled every 45 s. Around each local maximum, Brent's method finds the peak, and bisection finds the rise and set. Looking for *maxima* rather than for "is it up?" catches passes short enough to fit between two samples.

A pass can be seen by eye if the satellite is in sunlight while the ground is dark. The Sun's position comes from the Astronomical Almanac's short formula, and the satellite is in shadow when the Earth's disc covers the Sun's.

## How it was checked

| Part | Compared with |
|---|---|
| SGP4 | The 33 official test satellites; the reference C++ code on 19,832 real objects at five times up to a week ahead |
| WebAssembly build | The same official test data |
| Close-approach search | 27 approaches published by CelesTrak's SOCRATES service; brute force with one-second steps; one-object search against all-pairs search; one window against the same window split between threads |
| Passes | Elevation computed for every second of a day |
| Frames and Sun | Worked examples from Vallado's *Fundamentals of Astrodynamics* |
| Website | Unit tests, and a browser test that searches, selects and replays an approach |

CI also runs the C++ tests with the address and undefined-behaviour sanitizers.
