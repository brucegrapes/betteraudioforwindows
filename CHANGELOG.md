# Changelog

All notable changes to BetterAudioForWindows (called SurroundSwitch up to 0.1.1). Versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.4.0-beta] - 2026-12-23

### Added
- **Surround demo**: 40 seconds of music mixed live for your speakers and your room, with visuals that follow the sound. It introduces each speaker by name, so it also checks the wiring. Afterwards **Your turn** lets you drag a harp, voices or drums around the room. Start it with **Demo** at the top of the dashboard.
- Volume control with mute in the dashboard. It sets the same Windows volume as your keyboard's volume keys.
- The top strip now shows what is playing and in which mode, and has a preset picker on every page.
- **Test all speakers** plays the test sound on each speaker in turn, to check the wiring.
- A notice on the Sound page, with dimmed settings, when the playing app uses Fill mode and those settings have no effect.
- Warnings have a button to the Windows sound settings. The Full mode card says which apps are set up.

### Changed
- Rarely needed sound settings moved under **More settings**; help texts are shorter.
- The dashboard remembers the last page and works in narrow windows.
- *Hold to compare* is available only while an app is being upmixed.
- The processing load moved from the top strip to the Setup page.

### Fixed
- The scale beside the level meters did not line up with the bars.
- Test sounds ignored the Windows volume in Full mode, so they could be much louder than the music.
- Speaker colours were wrong after a light/dark switch while the dashboard was open.

## [0.3.0-beta] - 2026-12-22

### Added
- Own presets: save the current sound under a name on the Sound page, update it, delete it, or pick it from the tray menu (up to 24, stored in `settings.ini`).
- Drift correction: each app's audio is resampled by a tiny amount (at most 0.1 %) so the clocks of the silent output and the sound card stay in step. Long Full mode sessions should no longer skip.
- Experimental 7.1 output on devices set to 7.1: side and back speakers share the surround channels, the back pair 10 ms later. Not yet tested on real hardware.
- The dashboard says when the app is not running or was restarted, instead of freezing.
- Output format on the Setup page; `--out71` for testing; `tests/tone.cpp`, a tone player for silent devices.
- Portable zip on the GitHub releases page, made by `package.cmd`.
- MIT license (`LICENSE`), also shown in the exe's file properties.

### Changed
- **Cleaner loud bass.** The limiters now look ahead (3 ms, 1.3 ms in Fill mode) and hold through a full bass cycle. The old one bent the waveform: 1.5 % distortion on loud 40 Hz bass, now 0.002 %. Delay grows by the same 1.3 to 3 ms.
- Less work in the background: an idle upmixer is skipped, and the meters run only while the dashboard is open.
- Double-clicking a slider returns it to the current preset's value, not the global default.
- Side-surround 5.1 setups are opened with their own channel layout.
- Sharper tray icon at 125 % and 150 % scaling; it follows a light/dark change at once.

### Fixed
- **The Windows volume and mute had no effect in Full mode** when the silent output was the Windows default: the volume keys changed an output nobody hears. Full mode now follows that volume and mute, with every preset and with upmixing off.
- The dashboard no longer warns that apps on the silent output "are not upmixed" when that output is the default.
- Bass Boost raised only the subwoofer when *Small front speakers* was on, leaving a step at the crossover. The shelf now covers both sides.
- Apps whose main process and child process both play sound were captured twice, doubling the child's sound.
- Real 5.1 in Full mode lost its centre, subwoofer and rears when the silent output has 5.1 channels itself (stereo silent outputs are not affected).
- Turning upmixing off for an app cut the sound abruptly; it now fades.
- *Hold to compare* could stay on if the dashboard closed while the button was held.
- The tray icon could bring up a dead dashboard window from an earlier run.
- Invalid samples from an app could silence the filters until a restart; they are now dropped.
- Settings are saved when Windows shuts down, and a full disk no longer replaces them with a cut-off file.
- The dashboard API refuses unknown presets and malformed app rules.

## [0.2.0-beta] - 2026-12-22

### Renamed
- SurroundSwitch is now **BetterAudioForWindows**, with a new logo: exe, tray, dashboard, settings, README and build scripts.
  - The exe is `BetterAudioForWindows.exe` and has the logo as its icon, plus version information. `build.cmd` removes the old `SurroundSwitch.exe` from `dist`.
  - Settings in `dist\data` carry over. A *Start with Windows* entry under the old name is moved to the new name on first start.
  - If the old SurroundSwitch is still running, the new version says so and does not start, so an app is never upmixed twice.
  - The tray glyph uses the logo's blue-to-purple when upmix is on (darker shades on a light taskbar).

### Added
- Room page (Ctrl+3): a floor plan where you drag the speakers and your seat, with room width/depth, a metre grid and keyboard nudging (arrows 5 cm, Shift 25 cm). Clicking a speaker plays its test sound.
- Distance compensation, as on an AV receiver:
  - Full mode: per-speaker delay so all six channels arrive together, and inverse-distance level trims (attenuation only).
  - Fill mode: rear level matched to the fronts (−12 to +6 dB); no delays.
  - Subwoofer: delay only.
  - Delay changes crossfade over 10 ms, so moving a speaker during playback does not click.
- Per-speaker table (distance, angle, delay, level) and placement tips based on ITU-R BS.775 angles.
- `room=` line in `settings.ini`; `room` and `roomReset` dashboard commands; room layout and computed compensation in the state JSON.
- `--dev` command-line option: a test copy that runs next to the installed one (own instance lock, no tray icon or hotkey).
- Subwoofer controls modelled on Sony AV receivers:
  - **Subwoofer low limit** (15–60 Hz, default 25 Hz): a 24 dB/octave subsonic filter, so a small subwoofer is not driven below what it can play. Replaces the fixed 18 Hz, 12 dB/octave filter.
  - **Invert subwoofer**: polarity switch for when the subwoofer and fronts cancel at the seat.
  - **Subwoofer time alignment** (−10 to +10 ms, Full mode): plays the subwoofer earlier or later than the other speakers, like Sony's *LFE Time Alignment*.
- `version=` line in `settings.ini`.

### Changed
- **More natural bass** (Sony and KEF setup advice for systems with a subwoofer):
  - *Small front speakers* is on in every preset (it was on only in Bass Boost). In Full mode, bass below the crossover now moves from every speaker to the subwoofer and is never played twice. With it off, the fronts kept their bass and the subwoofer added a copy, which boomed below the crossover and cancelled around it (up to +3.3 dB at 35 Hz, −2 dB at 80 Hz in the new test).
  - The subwoofer gets the full bass of both fronts when they are small, and the fronts get the same subsonic filter as the subwoofer, so the two stay in phase through the crossover. Front + subwoofer now sum flat within 0.35 dB from 35 to 250 Hz.
  - Cinema, Cinema Hall and Music no longer add a +1.5–2 dB bass shelf or the 55 Hz punch. Bass is flat, as recorded; only Bass Boost lifts it (+6 dB shelf, punch reduced from 2.5 to 1 dB, rumble below 30 Hz removed).
  - Fill mode: the subwoofer is fed straight from the input instead of after the 512-sample analysis delay, so it arrives about 11 ms sooner against the app's own fronts.
  - Help texts for crossover (80 Hz THX, 100–150 Hz for small PC satellites), subwoofer level and punch.
  - Settings files from 0.1.x: five bass settings (subwoofer level, bass boost and its corner, punch, small front speakers) are reset once to the preset's new values. Everything else carries over.
- The Live speaker map draws each speaker in its real direction from the seat, from the Room page layout.
- Pages are now Live, Sound, Room, Apps, Setup (Ctrl+1 to Ctrl+5).
- The test sound and the Hold-to-compare original get the same front/level compensation as the upmix.

### Fixed
- The *Edited* badge next to the presets, and the "no apps" note on the Apps page, showed even when they should have been hidden.
- The dashboard's logo is served by the local server (it showed a broken image).

### Tests
- Bass checks: front + subwoofer sum flat within 1 dB at 35–250 Hz with small fronts; fronts and subwoofer in phase at the crossover; polarity inversion; ±2 ms time alignment exact to the sample; 22 Hz rumble removed by the low limit; Fill-mode subwoofer not held back by the analysis delay.
- Room compensation checks in `tests/dsp_test.cpp`: identity for the standard layout, delay alignment at 343 m/s, exact sample delay and level on both paths, click-free delay changes, text round trip and malformed input.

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
