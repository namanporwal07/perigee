`sgp4-ver.tle` and `sgp4-ver-expected.txt` are the official SGP4 verification
cases from Vallado, Crawford, Hujsak & Kelso, *Revisiting Spacetrack Report #3*
(AIAA 2006-6753), as redistributed with the MIT-licensed `sgp4` Python package.
The TLE file has each satellite's start time, stop time and step in minutes
appended to line 2. The expected file lists minutes since epoch, position (km)
and velocity (km/s) for each.

`socrates-expected.txt` holds 27 close approaches listed by CelesTrak's
[SOCRATES Plus](https://celestrak.org/SOCRATES/) service on 29 December 2026:
the two catalogue numbers, time (UTC), miss distance (km) and relative speed
(km/s). `socrates.csv` has the orbital elements that it used for them. SOCRATES
computes these with the commercial package STK, so it is an independent check.
