`sgp4-ver.tle` and `sgp4-ver-expected.txt` are the official SGP4 verification
cases from Vallado, Crawford, Hujsak & Kelso, *Revisiting Spacetrack Report #3*
(AIAA 2006-6753), as redistributed with the MIT-licensed `sgp4` Python package.
The TLE file has each satellite's start time, stop time and step in minutes
appended to line 2. The expected file lists minutes since epoch, position (km)
and velocity (km/s) for each.
