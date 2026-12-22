# SurroundSwitch (beta)

Plays stereo apps (YouTube, Crunchyroll, music players) over a full 5.1 speaker setup on Windows. SurroundSwitch extracts a centre channel, ambience for the rears and bass for the subwoofer. It switches on automatically per app or by hotkey, and its dashboard shows what is playing on each speaker live.

It runs entirely in user mode. **No drivers, services or audio effects are installed, and no device setting is changed.** Your Realtek and Windows drivers are untouched; quit the app and everything is exactly as it was.

> Version 0.1.0-beta. So far it has been tested only on silent virtual outputs (see [Test status](#test-status)). The first time you use it on your real speakers, start with the volume low.

---

## Quick start

1. Run `dist\SurroundSwitch.exe`. A speaker icon appears in the notification area and the dashboard opens.
2. Play a video in Edge, Firefox or the Crunchyroll app. In **Auto** mode media apps are upmixed as soon as they make sound.
3. Press **Ctrl + Alt + U** at any time to turn upmixing off and on again.

Closing the dashboard window does not stop SurroundSwitch. To quit, right-click the tray icon and choose **Exit**.

## Modes

| Mode | What gets upmixed |
|---|---|
| **Off** | Nothing. |
| **Auto** (default) | Known media apps: browsers, Crunchyroll, Netflix, Spotify, VLC, MPC, mpv, foobar2000 and more. |
| **Always** | Every app playing stereo on the 5.1 output. |

Per-app rules on the **Apps** page override the mode: **On** always upmixes that app and **Off** never does. Apps that already play real 5.1 or 7.1 are detected and left alone.

## Fill mode and Full mode

Windows has no supported way for one app to silence another app's sound without a driver, so SurroundSwitch offers two routes.

| | **Fill** (default, nothing to set up) | **Full** (best quality) |
|---|---|---|
| How | The app keeps playing its own front left/right; SurroundSwitch adds room ambience to the rears and deep bass to the subwoofer. | You route the app to a silent output (*Steam Streaming Speakers*). SurroundSwitch plays all six channels. |
| Centre | Not used. Voices stay in the fronts. | Full centre extraction; the fronts give up what moves to the centre. |
| Timing | Added channels arrive **about 50–70 ms** after the fronts. That is fine for ambience and deep bass, but a late copy of a voice sounds like an echo, so Fill never adds one. | All six channels are in step. Picture-to-sound delay grows by **about 65–80 ms**, inside the usual lip-sync tolerance when sound is late. |
| Setup | None. | Windows **Settings > System > Sound > Volume mixer**: set the app's output to *Speakers (Steam Streaming Speakers)*. The **Apps** page has a button for this. |

**Important for Full mode:** an app routed to the silent output is silent while SurroundSwitch is closed. To undo the routing, set the app back to **Default** in the volume mixer.

## Presets

The presets are modelled on published descriptions of well-known home-cinema modes. They are not licensed implementations, and SurroundSwitch is not affiliated with Dolby, Sony or Harman.

| Preset | Modelled on | In short |
|---|---|---|
| **Cinema** | Dolby Pro Logic II *Movie* | Focused centre dialogue; ambience and matrix-surround (out-of-phase) content to the rears with a 7 kHz roll-off and 10 ms delay; 80 Hz crossover. |
| **Cinema Hall** | Sony Digital Cinema Sound / *Cinema Studio* | Large-room early reflections in the rears and a gentle wrap-around, for a dubbing-stage sense of space. |
| **Bass Boost** | Harman-style bass shelf + Dolby 120 Hz LFE band | +6 dB shelf at 105 Hz, subwoofer +3 dB covering up to 120 Hz, punch at 55 Hz, deep bass taken off the satellites (Full mode), and 3 dB of headroom so it stays clean. |
| **Music** | Dolby Pro Logic II *Music* (wide centre, panorama) | Wide centre so vocals stay natural, soft rears with some wrap-around, no extra delay. |
| **Dialogue** | Dialogue-enhancement modes | Strong centre focus with a presence lift; quieter rears and subwoofer; light compression. Good for anime and talk videos. |
| **Night** | Late-night modes | Heavy compression, clear centre, low subwoofer. |

Every value can be adjusted on the **Sound** page. Double-click a slider to reset it, or use **Reset to preset**. Hold **Hold to compare** to hear the original stereo for A/B checks.

A note on the sources: Pro Logic II's modes and controls, Sony DCS, the THX 80 Hz crossover, Dolby's 120 Hz LFE band and the Harman bass-shelf range are all documented (see [Sources](#sources)). The 7 kHz rear roll-off and 10 ms rear delay are values commonly described for matrix decoders; I could not confirm them in a primary source.

## The dashboard

The tray icon opens the dashboard in a separate Edge app window. It also opens from the URL in `dist\data\dashboard-url.txt` while the app is running.

| Page | Shortcut | What it shows |
|---|---|---|
| **Live** | Ctrl+1 | Speaker map lit by live level (click a speaker for a 2-second test sound), six channel meters with peak hold, spectrum per channel, 30-second level history. The inner ring and white bar show what SurroundSwitch itself adds. |
| **Sound** | Ctrl+2 | Presets and all parameters, grouped as Centre, Surround, Subwoofer and Output. |
| **Apps** | Ctrl+3 | Every app playing sound: route, content (stereo/multichannel), status, level and per-app rule. Ctrl+F filters the list. |
| **Setup** | Ctrl+4 | Output choice, Start with Windows, engine health (delay, underruns, limiter) and the safety summary. |

Ctrl+Tab cycles the pages. The UI follows the Windows light/dark setting and accent colour, using the [Argus design principles](https://argustask.com/en/docs/design/).

## Safety and footprint

- It uses only documented Windows audio APIs: per-app *process loopback* capture (read-only), one ordinary shared-mode output stream, and endpoint loopback for the meters.
- It never changes the default device, speaker configuration, sample rate, enhancements, effects chain (APOs) or driver settings.
- A safety limiter sits on every output: 0.5 dB below full scale for the five main channels and separately for the subwoofer.
- The dashboard server listens on 127.0.0.1 only. It needs a random per-run token and refuses requests from other hosts or websites.
- Files are written only next to the exe, in `dist\data\`: `settings.ini`, `log.txt` (rotated at 512 KB), `dashboard-url.txt` and `dashboard-profile\` (the dashboard window's own Edge profile).
- The registry is touched only if you turn on **Start with Windows**, which writes `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\SurroundSwitch`.

**To remove it:** turn off *Start with Windows* if you enabled it, set any app you routed for Full mode back to *Default*, quit from the tray, and delete the folder.

## Test status

Checked so far:
- **Offline DSP checks** (`build_test.cmd`), all passing:
  - centre/left/diffuse/anti-phase/bass steering
  - Fill mode leaving the fronts alone
  - echo guards: in Fill mode no centre and no voice in the rears for every preset; no dialogue in the hall reflections; a voice mixed with ambience adds under 1 dB to the rears
  - clip safety of every preset at full scale
  - latency and centre alignment
- **End-to-end on silent Steam virtual devices** (no sound on the real speakers): capture → upmix → output on both routes; 48,000 frames/s in and out; no underruns or resyncs once running. The output queue adapts in the first second, with at most 4 brief dropouts. DSP load is about 4–5 % of real time.
- **Dashboard**: all four pages, live meters and spectrum, preset changes and saved settings. The API refuses a wrong token, a foreign `Host` header and cross-site POSTs.

Not yet verified:
- Listening on the real Realtek 5.1 speakers.
- Real YouTube and Crunchyroll streams. If Crunchyroll is not picked up in Auto mode, set its rule to **On** on the Apps page.

## Known limitations

- **Clock drift:** in Full mode the silent output and the Realtek card run on different clocks. With no resampler yet, a small skip ("resync") can happen occasionally in long sessions. The count is on the Setup page.
- **Fill-mode delay**, as described above.
- Apps using exclusive-mode WASAPI or ASIO bypass the Windows mixer and cannot be captured.
- Needs Windows 10 build 20348 or later (Windows 11 recommended). This PC runs an Insider build, where audio APIs can change.

## Command line

```
SurroundSwitch.exe [--no-dashboard] [--target <name part>] [--sink <name part>] [--port <n>]
```

| Option | Meaning |
|---|---|
| `--no-dashboard` | Start in the tray without opening the dashboard (used by Start with Windows). |
| `--target` | Output to upmix onto, matched by part of its name. Default: the default device if it has 6+ channels, else the first 6+ channel output. |
| `--sink` | Silent output for Full mode. Default: *Steam Streaming Speakers*. |
| `--port` | Dashboard port (default 47811, then the next free one). |

## Building

Needs Visual Studio 2019 or newer with **Desktop development with C++** and Windows SDK 10.0.20348+. `tools\vsenv.cmd` finds the compiler through vswhere.

```
.\build.cmd         rem dist\SurroundSwitch.exe + dist\ui
.\build_test.cmd    rem offline DSP checks
.\build_spike.cmd   rem build\spike.exe diagnostics tool
```

On this PC cmd does not run scripts from the current folder by bare name, so keep the `.\`.

`build\spike.exe` is a small diagnostics tool:
- `tone <device> <secs>` plays a 440/660 Hz test tone.
- `sessions <device>` lists audio sessions.
- `capture <pid> <channels> <secs>` measures a process-loopback capture.

Use the silent Steam devices with it to avoid sound on the speakers.

### Project layout

| Path | Contents |
|---|---|
| `src/dsp.h` | Header-only DSP: STFT upmixer, crossover/LFE, EQ, reflections, compressor, limiters, presets and parameter table. |
| `src/engine.*` | Device and session scanning, per-app capture threads, render and monitor threads, JSON state. |
| `src/server.*` | Localhost HTTP + Server-Sent Events server for the dashboard. |
| `src/main.cpp` | Tray icon, menu, hotkey, settings file, autostart, dashboard window. |
| `src/util.h` | Strings, JSON helpers, paths, log. |
| `ui/` | Dashboard (plain HTML/CSS/JS, no external resources). |
| `tests/` | `dsp_test.cpp` (offline checks) and `spike.cpp` (diagnostics). |
| `tools/vsenv.cmd` | Locates the MSVC environment. |

The version string is `kVersion` in `src/main.cpp`. Record changes in [CHANGELOG.md](CHANGELOG.md).

### How the upmix works

Each block of stereo is analysed in the frequency domain:
- FFT size 1024 (Full) or 512 (Fill), sqrt-Hann window, 75 % overlap.
- Time- and frequency-smoothed cross-spectra give a per-bin estimate of how centred, how diffuse and how anti-phase the sound is.
- Centred energy goes to the centre. Diffuse, uncorrelated ambience and anti-phase (matrix-encoded) content go to the rears. The front gain is reduced to keep total power constant.
- Bass is kept out of the centre and rears. The subwoofer gets a 4th-order Linkwitz-Riley low-pass.

Time-domain stages then add:
- dialogue presence EQ
- bass shelf and punch
- rear delay and high-cut
- early reflections (Cinema Hall)
- optional night compression
- the safety limiters

## Sources

- Dolby Pro Logic II modes and controls (Panorama, Dimension, Center Width): [Dolby DP564 manual](https://www.manualsdir.com/manuals/76739/dolby-laboratories-dp564.html?page=36), [Samsung support: Dolby Pro Logic II modes](https://www.samsung.com/sg/support/tv-audio-video/how-to-use-dolby-pro-logic-2-mode-in-audio-setting/)
- Sony Digital Cinema Sound / Cinema Studio: [Sony Pro Audio story](https://www.sony.co.jp/en/Products/proaudio/en/story/story04.html), [Sony STR-DE1075 manual](https://www.manualsdir.com/manuals/445346/sony-str-de1075.html?page=27)
- Bass management, 80 Hz THX crossover, 120 Hz LFE: [Audioholics: Bass management](https://www.audioholics.com/subwoofer-setup/bass-management-the-right-stuff), [Audioholics: LFE crossover](https://audioholics.com/subwoofer-setup/setting-the-subwoofer-lfe-crossover-for-best-performance)
- Harman bass shelf: [Crutchfield visits Harman](https://www.crutchfield.com/S-DxrAFq0HpTW/learn/crutchfield-visits-harman.html)
- Upmix method: C. Avendano & J.-M. Jot, "A frequency-domain approach to multichannel upmix", JAES 2004.
- Windows process loopback: [AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS](https://learn.microsoft.com/en-us/windows/win32/api/audioclientactivationparams/ns-audioclientactivationparams-audioclient_process_loopback_params)
- UI: [Argus design principles](https://argustask.com/en/docs/design/)

Dolby, Pro Logic, Sony, Digital Cinema Sound, THX and Harman are trademarks of their owners.
