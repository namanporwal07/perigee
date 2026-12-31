# Perigee

Every tracked satellite on a live 3D globe, with a search for the ones about to pass close to each other, and a simulator for what happens if one breaks up.

**[Open the live site](https://namanporwal07.github.io/perigee/)** · [How it works](docs/ALGORITHMS.md)

![The globe with about 20,000 satellites and the closest approaches of the day](docs/screenshot.png)

- **Tracks about 20,000 objects**: working satellites, rocket bodies and debris, from [CelesTrak](https://celestrak.org) data refreshed three times a day.
- **Finds close approaches** by checking all 197 million pairs over the next two days, and replays each one in 3D.
- **Watches satellites you pick**, and warns when anything will come within 1 to 10 km of them in the next three days.
- **Breaks satellites up**, using NASA's standard break-up model. It tracks up to 5,000 pieces of debris, finds the satellites they threaten, and estimates how long they stay in orbit.
- **Predicts passes** over your location, and says which ones you could see by eye.

![The debris of a 9-tonne rocket stage a few minutes after it was hit](docs/breakup.jpg)

The orbit prediction, collision search and break-up simulation are written in C++20 with no libraries. The same code is a command line tool, and runs in the browser as WebAssembly. There is no server: the site is static files on GitHub Pages.

## Results

| | |
|---|---|
| SGP4 against the 33 published test satellites (666 states) | within 5 mm |
| SGP4 against the reference C++ code, for 19,832 real objects up to a week ahead | within 0.004 mm |
| Close approaches against CelesTrak's [SOCRATES](https://celestrak.org/SOCRATES/) service, which uses the commercial package STK | 27 of 27 found, within 1 m and 1 ms |
| Close-approach search against brute force | same set of approaches |
| Simulated debris against direct integration of the laws of motion, after one orbit | typically 0.4 km apart, 2.4 km at worst |
| Share of debris still in orbit, against two real break-ups (Fengyun-1C and Cosmos 1408) | within 9 percentage points in every year checked |
| The same for two others (Iridium 33 and Cosmos 2251) | the real debris came down faster ([details](docs/ALGORITHMS.md#6-breaking-a-satellite-up)) |
| All pairs of 19,832 objects over 24 hours, 4 cores | 6.3 s |
| One thread, 30,000 objects, compared with checking every pair | about 60 times faster |

"Within" describes how closely the code follows the SGP4 model. The model itself, fed with public data, is only good to about a kilometre near the time of measurement, and drifts by a few kilometres a day.

## How it fits together

```
 GitHub Actions, 3 times a day                  Browser
┌───────────────────────────────┐    ┌──────────────────────────────────────┐
│ CelesTrak ─► catalog.csv      │    │ main thread    globe, panels         │
│                 │             │───►│ worker         positions once a minute│
│        C++ command line tool  │    │ workers × n    close-approach search │
│                 ▼             │    │        all running the same C++      │
│          conjunctions.json    │    │ GPU            in-between positions  │
└───────────────────────────────┘    └──────────────────────────────────────┘
```

Three ideas do most of the work. [docs/ALGORITHMS.md](docs/ALGORITHMS.md) explains them properly.

1. **Run SGP4 once a minute, not once a frame.** Between those points a cubic curve that matches position and velocity at both ends is within about 12 m. The graphics card evaluates the curve, so 20,000 satellites move smoothly for almost no CPU time. The collision search uses the same trick.
2. **Only compare neighbours.** Space is split into cubes big enough that two objects about to meet must be in the same or touching cubes, so nearly all pairs are never looked at.
3. **Split the search by time.** Each worker takes its own slice of the day, so they share nothing and need no locks.

## Build it

You need CMake, a C++20 compiler, Node 22 and the [Emscripten SDK](https://emscripten.org).

```sh
# Engine, command line tool and tests
cmake -S core -B build && cmake --build build --parallel
ctest --test-dir build --output-on-failure

# Website, with made-up satellites so that nothing is downloaded
scripts/synthetic-data.sh web/public/data
scripts/build-wasm.sh
cd web && npm ci && npm run dev
```

`scripts/update-data.sh web/public/data` fetches real satellites instead. Please run it at most every two hours, which is CelesTrak's limit.

## Command line

```sh
perigee passes catalog.csv --sat 25544 --lat 51.5 --lon -0.17      # ISS over London
perigee screen catalog.csv --sat 20580 --hours 72 --km 2           # near misses with Hubble
perigee screen catalog.csv --hours 24                              # everything against everything
perigee breakup catalog.csv --sat 22566 --mass 9000 --junk 20      # hit a rocket stage with 20 kg of junk
perigee bench
```

## Layout

| Folder | Contents |
|---|---|
| `core/src` | SGP4, reference frames, pass prediction, close-approach search, break-up model (C++) |
| `core/tests` | Published test vectors, and brute-force versions to compare against |
| `core/wasm`, `core/cli` | The two front ends to the engine |
| `web/src/engine` | Typed wrapper and Web Workers |
| `web/src/scene` | Globe, shaders and keyframes (three.js) |
| `web/src/ui` | Panels, in plain TypeScript |

## Limits

- Public orbit data comes without error estimates, so real collision warnings cannot be made from it. The "at most" chance shown is the worst case over all possible errors.
- Satellites that manoeuvre will not be where the data says until it is next updated. Operators of the big constellations dodge constantly, so many predicted approaches never happen.
- A simulated break-up is one random draw. The totals mean something, but no single near miss does, and the masses are guesses unless you type them in.
- Only debris from four large break-ups is included, not all of the roughly 30,000 tracked objects.

## Credits

Orbit data from [CelesTrak](https://celestrak.org), by T.S. Kelso. SGP4 follows [Vallado, Crawford, Hujsak and Kelso (2006)](https://celestrak.org/publications/AIAA/2006-6753/), and was checked against the MIT-licensed [`sgp4`](https://pypi.org/project/sgp4/) package. The break-up model is from [Johnson et al. (2001)](https://doi.org/10.1016/S0273-1177%2801%2900423-9). Earth images from NASA Visible Earth. Built with Claude Code.
