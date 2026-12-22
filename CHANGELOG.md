# Changelog

All notable changes to SurroundSwitch. Versions follow [Semantic Versioning](https://semver.org/).

## [0.1.0-beta] - 2026-12-22

First beta.

### Added
- Stereo to 5.1 upmix engine: frequency-domain centre and ambience extraction, matrix (anti-phase) surround steering, LR4 crossover with LFE, bass shelf and punch, dialogue EQ, rear delay and high-cut, early reflections, night compressor, separate main and LFE safety limiters, and an A/B bypass.
- Per-app capture through Windows process loopback. Fill route (adds C/LFE/rears to an app's own fronts) and Full route (app routed to a silent output; SurroundSwitch plays all six channels).
- Multichannel content detection: real 5.1/7.1 sources are passed through, not upmixed.
- Modes Off / Auto (media apps) / Always, per-app On/Off rules, Ctrl+Alt+U hotkey.
- Presets: Cinema, Cinema Hall, Bass Boost, Music, Dialogue, Night.
- Tray app with menu, optional Start with Windows, settings saved to `data\settings.ini`.
- Localhost dashboard (token-protected) with Live, Sound, Apps and Setup pages: speaker map, channel meters, spectrum, level history, preset and parameter controls, app table, engine health.
- Offline DSP checks (`tests/dsp_test.cpp`) and the diagnostics tool (`tests/spike.cpp`).
- Adaptive output queue that grows only if the device runs dry, plus a rate/underrun diagnostics line in `data\log.txt` every 10 s.
