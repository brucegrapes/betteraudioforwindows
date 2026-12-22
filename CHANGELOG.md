# Changelog

All notable changes to SurroundSwitch. Versions follow [Semantic Versioning](https://semver.org/).

## [0.1.1-beta] - 2026-12-22

### Fixed
- Voices echoed in Fill mode. Everything Fill adds arrives 50-70 ms after the app's own fronts, and the centre channel, wrap-around and hall reflections all carried a late copy of the voice. Fill mode now adds only voice-free ambience to the rears and bass below 80 Hz to the subwoofer; the centre speaker is used in Full mode only.

### Changed
- Rear ambience removes the centre-correlated part of each frequency bin (Wiener estimate). A voice sharing a bin with wide music no longer leaks into the rears.
- Room reflections (Hall / room) are built from the rear ambience difference signal instead of the full mix, so dialogue never gets echoes, in either mode.
- Apps page shows Fill-route apps as "Fill: rears + sub". Centre, focus, dialogue and wrap-around are marked as Full-mode settings.
- build.cmd stops with a clear message if SurroundSwitch is running, instead of a link error.

### Tests
- New echo guards in `tests/dsp_test.cpp`:
  - In Fill mode, no centre output and no centred voice in the rears for every preset.
  - Hall reflections without dialogue.
  - A voice mixed with wide ambience adding less than 1 dB to the rears.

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
