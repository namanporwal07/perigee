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

## 6. Breaking a satellite up

The simulator answers three questions: what pieces come out, where they go, and how long they stay up.

**What comes out** (`breakup.cpp`). NASA's Standard Breakup Model is a set of distributions fitted to satellites blown up on the ground and to real break-ups. The number of pieces larger than `L` metres is

$$N_{\text{explosion}} = 6\,L^{-1.6} \qquad N_{\text{collision}} = 0.1\,M^{0.75}\,L^{-1.71}$$

A collision destroys both objects if it carries over 40 J per gram of the larger one, and then `M` is their total mass in kg. Below that, the larger one is left with a hole. At 10 km/s, 0.8 kg is enough to destroy a one-tonne satellite.

Each piece gets a size from that power law, then a ratio of area to mass, which is drawn from a mix of two bell curves: one for dense metal and one for light panels. The ratio decides its mass, how hard it is thrown (light pieces go faster), and later how strongly the air slows it. The direction is random. If the pieces together weigh more than the satellite did, some of the largest are dropped.

**Where they go** (`orbit_fit.cpp`). Every piece starts at the satellite's position with its velocity plus a kick. To track it with SGP4 like everything else, it needs mean elements, and SGP4 only works in the other direction. So the program guesses, runs SGP4, and moves the guess by the difference:

$$x_{n+1} = x_n + \left(x_{\text{wanted}} - \text{SGP4}(x_n)\right)$$

This usually settles within 0.1 m. It uses equinoctial elements, because the usual ones include "the angle to the lowest point", which means nothing on a circular orbit and would make the guesses jump about.

The debris is then checked against the catalogue with the search from section 3. Only pairs of one piece and one satellite are compared, so the dense cloud just after the break-up costs nothing extra.

**How long they stay up** (`drag.cpp`). SGP4 is only meant for days or weeks. For years, the program adds up the drag over one whole orbit (King-Hele's method), which gives how fast the orbit shrinks, and takes steps of up to three months. The density of the air comes from a table made with the NRLMSISE-00 model. It depends heavily on the Sun: at 500 km the air is 18 times denser at the peak of the 11-year solar cycle than at the bottom, so the simulation follows the real and predicted cycle. That is what makes the curve come down in steps.

### Against real break-ups

Share of the pieces still in orbit, simulated and counted from the public catalogue:

| Break-up | Height | 2015 | 2020 | 2025 | 2027 |
|---|---|---|---|---|---|
| Fengyun-1C, 2007 | 855 km | 83% (real 86%) | 82% (81%) | 75% (69%) | 72% (65%) |
| Cosmos 1408, Nov 2021 | 478 km | | | 3% (1%) | |
| Cosmos 2251, 2009 | 788 km | 78% (72%) | 75% (64%) | 64% (44%) | 59% (35%) |
| Iridium 33, 2009, with 3 times the area | 778 km | 62% (64%) | 54% (53%) | 35% (23%) | 30% (18%) |

Cosmos 1408 was low enough for most of its debris to come down quickly: 23% (21%) was left at the start of 2023 and 7% (4%) a year later.

Iridium satellites were built from light composites, and NASA [measured](https://ntrs.nasa.gov/api/citations/20100035122/downloads/20100035122.pdf) about three times the model's area for each kilogram of their debris. The row above includes that. The website does not know what a satellite is made of, so for Iridium 33 it would predict that the debris stays up far too long.

Cosmos 2251 is a real disagreement. NASA found that its debris matches the break-up model, so the drag is the likelier cause, but I have not found out why. Nothing was tuned to improve these numbers.

## How it was checked

| Part | Compared with |
|---|---|
| SGP4 | The 33 official test satellites; the reference C++ code on 19,832 real objects at five times up to a week ahead |
| WebAssembly build | The same official test data |
| Close-approach search | 27 approaches published by CelesTrak's SOCRATES service; brute force with one-second steps; one-object search against all-pairs search; one window against the same window split between threads |
| Passes | Elevation computed for every second of a day |
| Frames and Sun | Worked examples from Vallado's *Fundamentals of Astrodynamics* |
| Break-up model | The published formulas, and the averages of the published distributions |
| Orbits of debris | Runge-Kutta integration of gravity with the Earth's bulge |
| Debris search | The all-pairs search, keeping only pairs with one object from each group |
| Decay | The four real break-ups above |
| Website | Unit tests, and a browser test that searches, replays an approach, and breaks up a satellite |

CI also runs the C++ tests with the address and undefined-behaviour sanitizers.
