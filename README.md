<p align="center"><img src="assets/logo.png" alt="BetterAudioForWindows logo" width="360"></p>

# BetterAudioForWindows (beta)

**Home-theatre sound for Windows PCs.**

Connect a 5.1 speaker system to a PlayStation, an Xbox or a TV and every speaker plays. Games come out in true surround, and the TV, soundbar or AV receiver upmixes ordinary stereo, so the centre, the rears and the subwoofer join in for films and music too. Connect the same speakers to a Windows PC and most of what you hear (YouTube, Crunchyroll, Netflix in the browser, Spotify) comes from the two front speakers only, because Windows itself does not upmix stereo.

BetterAudioForWindows is that missing piece. It turns the stereo of any app into 5.1 the way a home-theatre receiver does:

- a **centre channel** that keeps dialogue anchored to the screen
- **ambience and matrix surround** in the rear speakers
- **managed, phase-aligned bass** for the subwoofer, never played twice
- **speaker-distance compensation** for your room, set by dragging speakers on a floor plan
- **presets** modelled on Dolby Pro Logic II and Sony's cinema modes, from Cinema to Bass Boost
- a **surround demo**, mixed live for your speakers, that shows what they can do in 40 seconds

So **YouTube plays in 5.1** on your PC, and so do Crunchyroll, Netflix in the browser and Spotify, with no extension and no special videos (see [YouTube in 5.1](#youtube-in-51)). It switches on per app, automatically or with a hotkey, and its dashboard shows live what every speaker is playing.

The goal is the best sound a multichannel speaker setup can give on Windows, on a par with consoles and TVs. It handles 5.1 today, with first, still untested, support for 7.1 setups.

It runs entirely in user mode. **No drivers, services or audio effects are installed, and no device setting is changed.** Your Realtek and Windows drivers are untouched; quit the app and everything is exactly as it was.

> Beta version, previously called SurroundSwitch (see [Upgrading from SurroundSwitch](#upgrading-from-surroundswitch-01x)). Most testing so far was done on silent virtual outputs (see [Test status](#test-status)). The first time you use it on your real speakers, start with the volume low.

---

## Quick start

1. Download the portable zip from the [releases page](https://github.com/brucegrapes/betteraudioforwindows/releases), extract it to a folder of your own (not *Program Files*) and run `BetterAudioForWindows.exe`. Nothing is installed. The exe is not code-signed, so Windows SmartScreen may warn about an unknown publisher. A speaker icon appears in the notification area and the dashboard opens.
2. Play a video in Edge, Firefox or the Crunchyroll app. In **Auto** mode media apps are upmixed as soon as they make sound.
3. Press **Ctrl + Alt + U** at any time to turn upmixing off and on again.

Closing the dashboard window does not stop BetterAudioForWindows. To quit, right-click the tray icon and choose **Exit**.

## Surround demo

Press **Demo** at the top of the dashboard for 40 seconds of surround sound. It is not a recording: about 50 separate sounds are placed and moved around your speakers live, using the positions from your [Room page](#room-compensation), while the picture shows where each sound is and how loud every speaker really plays.

- **It introduces every speaker by name**, so you also hear whether one is wired to the wrong place.
- **Your turn** hands you a harp, voices or drums to drag around the room.
- **Start with the volume low.** The opening is quiet, the finale is loud. **Esc** or **Stop** fades it out at any time.
- It works in every mode, also with upmixing **Off**. Sound that BetterAudioForWindows adds to other apps fades out while it plays; pause the apps themselves first.

The sounds and the script (`score.txt`) are in the `demo` folder next to the exe. The music is *New Sunrise* by nene, released into the public domain (CC0); see [Sources](#sources).

## YouTube in 5.1

Almost every YouTube video is stereo, and that is what your browser plays on Windows. BetterAudioForWindows turns it into 5.1 in software, so YouTube fills all six speakers. You need no browser extension, no YouTube setting and no special 5.1 videos.

- **Just press play.** In **Auto** mode, Edge, Chrome, Firefox, Brave, Opera and Vivaldi are upmixed as soon as they make sound.
- **Fill mode** (the default, nothing to set up): rear ambience and subwoofer bass are added straight away. Voices stay in the front speakers.
- **Full mode** (best quality): dialogue moves to the centre speaker and all six speakers play in step. Set your browser's output to *Steam Streaming Speakers* once (the **Apps** page has a button for it). This applies to every tab of that browser. See [Fill mode and Full mode](#fill-mode-and-full-mode).
- **Pick a preset** for what you watch: **Cinema** for films and trailers, **Music** for music videos, **Dialogue** for talk videos, podcasts and anime, **Bass Boost** for EDM and action.

The same works for any site that plays in the browser: Crunchyroll, Netflix, Twitch and more.

## Modes

| Mode | What gets upmixed |
|---|---|
| **Off** | Nothing. |
| **Auto** (default) | Known media apps: browsers, Crunchyroll, Netflix, Spotify, VLC, MPC, mpv, foobar2000 and more. |
| **Always** | Every app playing stereo on the 5.1 output. |

Per-app rules on the **Apps** page override the mode: **On** always upmixes that app and **Off** never does. Apps that already play real 5.1 or 7.1 are detected and left alone.

## Fill mode and Full mode

Windows has no supported way for one app to silence another app's sound without a driver, so BetterAudioForWindows offers two routes.

| | **Fill** (default, nothing to set up) | **Full** (best quality) |
|---|---|---|
| How | The app keeps playing its own front left/right; BetterAudioForWindows adds room ambience to the rears and deep bass to the subwoofer. | You route the app to a silent output (*Steam Streaming Speakers*). BetterAudioForWindows plays all six channels. |
| Centre | Not used. Voices stay in the fronts. | Full centre extraction; the fronts give up what moves to the centre. |
| Timing | Added channels arrive **about 50–70 ms** after the fronts. That is fine for ambience and deep bass, but a late copy of a voice sounds like an echo, so Fill never adds one. | All six channels are in step. Picture-to-sound delay grows by **about 65–80 ms**, inside the usual lip-sync tolerance when sound is late. |
| Setup | None. | Windows **Settings > System > Sound > Volume mixer**: set the app's output to *Speakers (Steam Streaming Speakers)*. The **Apps** page has a button for this. |

**Volume in Full mode:** if the silent output is your Windows default, the volume keys, the taskbar slider and the dashboard's volume control all set Full mode sound (mute too). If you routed only single apps to it, use the volume of your 5.1 speakers. The app's own volume always works.

**Important for Full mode:** an app routed to the silent output is silent while BetterAudioForWindows is closed. To undo the routing, set the app back to **Default** in the volume mixer.

## Presets

The presets are modelled on published descriptions of well-known home-cinema modes. They are not licensed implementations, and BetterAudioForWindows is not affiliated with Dolby, Sony or Harman.

| Preset | Modelled on | In short |
|---|---|---|
| **Cinema** | Dolby Pro Logic II *Movie* | Focused centre dialogue; ambience and matrix-surround (out-of-phase) content to the rears with a 7 kHz roll-off and 10 ms delay; bass below 80 Hz managed to the subwoofer and kept flat. |
| **Cinema Hall** | Sony Digital Cinema Sound / *Cinema Studio* | Large-room early reflections in the rears and a gentle wrap-around, for a dubbing-stage sense of space. |
| **Bass Boost** | Harman-style bass shelf + Dolby 120 Hz LFE band | +6 dB shelf at 105 Hz, all bass up to 120 Hz managed to the subwoofer, a touch of punch at 55 Hz, rumble below 30 Hz removed, and 3 dB of headroom so it stays clean. |
| **Music** | Dolby Pro Logic II *Music* (wide centre, panorama) | Wide centre so vocals stay natural, soft rears with some wrap-around, no extra delay. |
| **Dialogue** | Dialogue-enhancement modes | Strong centre focus with a presence lift; quieter rears and subwoofer; light compression. Good for anime and talk videos. |
| **Night** | Late-night modes | Heavy compression, clear centre, low subwoofer. |

Every value can be adjusted on the **Sound** page. Double-click a slider to return it to the preset, or use **Reset to preset** for all of them. To keep your own sound, type a name and choose **Save**: up to 24 own presets appear next to the built-in ones and in the tray menu. Hold **Hold to compare** to hear the original stereo for A/B checks.

A note on the sources: Pro Logic II's modes and controls, Sony DCS, the THX 80 Hz crossover, Dolby's 120 Hz LFE band and the Harman bass-shelf range are all documented (see [Sources](#sources)). The 7 kHz rear roll-off and 10 ms rear delay are values commonly described for matrix decoders; I could not confirm them in a primary source.

## The dashboard

The tray icon opens the dashboard in a separate Edge app window. It also opens from the URL in `dist\data\dashboard-url.txt` while the app is running.

The strip at the top shows on every page: what is playing and in which mode, a preset picker, the Windows volume with mute, the output peak and the sound delay.

| Page | Shortcut | What it shows |
|---|---|---|
| **Live** | Ctrl+1 | Speaker map lit by live level, each speaker drawn in its real direction from your seat (click a speaker for a 2-second test sound, or **Test all speakers** to check the wiring one by one), six channel meters with peak hold, spectrum per channel, 30-second level history. The inner ring and thin bar show what BetterAudioForWindows itself adds. |
| **Sound** | Ctrl+2 | Presets and all parameters, grouped as Centre, Surround, Subwoofer and Output; the rarely needed ones are under **More settings**. Settings that need Full mode are dimmed while the playing app uses Fill mode. |
| **Room** | Ctrl+3 | Floor plan of your room: drag the speakers and your seat (arrow keys move 5 cm, Shift+arrow 25 cm). BetterAudioForWindows compensates each speaker's delay and level for its distance, and suggests better angles. See [Room compensation](#room-compensation). |
| **Apps** | Ctrl+4 | Every app playing sound: route, content (stereo/multichannel), status, level and per-app rule. Ctrl+F filters the list. |
| **Setup** | Ctrl+5 | Output choice, Start with Windows, engine health (delay, underruns, limiter) and the safety summary. |

Ctrl+Tab cycles the pages, and the dashboard reopens on the page you used last. It adapts to narrow windows. The UI follows the Windows light/dark setting and accent colour, using the [Argus design principles](https://argustask.com/en/docs/design/).

## Room compensation

Speakers are rarely all the same distance from the sofa. A nearer speaker is heard earlier and louder, which pulls the sound towards it. The Room page fixes this the way an AV receiver's speaker-distance setup does:

1. Enter the room's width and depth (it is drawn with the screen at the top).
2. Drag each speaker and your seat to where they really are. For best results, measure from your head to each speaker.
3. Leave **Compensate for speaker distances** on.

What BetterAudioForWindows then does (sound travels about 2.9 ms per metre):

| | Delay | Level |
|---|---|---|
| **Full mode** | Nearer speakers are delayed so all six arrive at your seat together (up to 40 ms). | Nearer speakers are turned down by the inverse-distance law (−6 dB per halving of distance) to match the farthest main speaker, down to −12 dB. Nothing is ever raised, so nothing can clip. |
| **Fill mode** | None: the app plays your fronts itself and the channels BetterAudioForWindows adds already arrive 50–70 ms late. | Rear level matched to the average front distance, −12 to +6 dB. |
| **Subwoofer** | Same delay rule as the other speakers. Fine-tune by ear with *Subwoofer time alignment* (see [Natural bass](#natural-bass)). | Not changed: bass at the seat depends on room modes more than distance. Set it by ear with *Subwoofer level*. |

Delay changes are crossfaded over 10 ms, so dragging a speaker while audio plays never clicks. The test sound and the *Hold to compare* original are level-matched the same way. **Standard layout** resets to ITU-R BS.775 (every speaker 1.8 m away, fronts at ±30°, surrounds at ±110°), where no compensation is needed. The page also points out speakers outside the recommended angles (fronts 22–30°, surrounds 90–120°) or very close to you.

## Natural bass

A home-theatre receiver does not just add a subwoofer: it *manages* the bass. BetterAudioForWindows does the same, following Sony's receiver setup guides and KEF's advice for systems with a subwoofer (see [Sources](#sources)).

- **Small front speakers** (on in every preset; Full mode). Bass below the crossover moves from the fronts, centre and rears to the subwoofer through matched 4th-order Linkwitz-Riley filters. Nothing is played twice and the fronts and subwoofer stay in phase, so the bass at your seat is as flat as the recording (within 0.35 dB from 35 to 250 Hz in the offline test). Turning it off is Sony's *Large* setting: the fronts keep their bass and the subwoofer adds a copy, which is louder but booms below the crossover and goes thin around it.
- **Crossover.** 80 Hz is the THX reference for bookshelf speakers. Small PC satellites usually need 100–150 Hz.
- **Subwoofer level.** With small fronts the subwoofer carries all the low bass. Set it by ear so that low notes sound as loud as the rest.
- **Subwoofer low limit** (default 25 Hz). Removes rumble below what your subwoofer can play cleanly. Set it near the subwoofer's lowest rated frequency; small PC subwoofers usually stop around 35–40 Hz.
- **Invert subwoofer** and **Subwoofer time alignment** (Full mode, ±10 ms, like Sony's *LFE Time Alignment*). If bass around the crossover sounds thin at your seat, or kick drums feel detached from the bass, try these.
- **Only Bass Boost lifts the bass.** The other presets keep it flat, as recorded.

In Fill mode the app plays its own full-range fronts, so the subwoofer can only add bass below 80 Hz. It is fed straight from the input to keep it as close in time as possible, but it still arrives 50–70 ms after the fronts. **For the most natural bass, use Full mode.**

## Upgrading from SurroundSwitch 0.1.x

BetterAudioForWindows is the new name of SurroundSwitch. To upgrade:

1. Quit SurroundSwitch from its tray icon (**Exit**). If it is still running, BetterAudioForWindows tells you and does not start, so the two never upmix the same app twice.
2. Build or copy the new version into the same `dist` folder. `build.cmd` removes the old `SurroundSwitch.exe`.
3. Start `BetterAudioForWindows.exe`. Your settings in `dist\data\settings.ini` carry over, except five bass settings (subwoofer level, bass boost and its corner, punch, small front speakers), which are reset once to your preset's new values (see [Natural bass](#natural-bass)). If **Start with Windows** was on, its entry is moved to the new name on first start.

## Safety and footprint

- It uses only documented Windows audio APIs: per-app *process loopback* capture (read-only), one ordinary shared-mode output stream, and endpoint loopback for the meters.
- It never changes the default device, speaker configuration, sample rate, enhancements, effects chain (APOs) or driver settings. It sets the Windows volume only when you move the volume control in the dashboard.
- A safety limiter sits on every output: 0.5 dB below full scale for the five main channels and separately for the subwoofer. It looks 3 ms ahead (1.3 ms in Fill mode), so loud bass is turned down smoothly instead of being distorted.
- The dashboard server listens on 127.0.0.1 only. It needs a random per-run token and refuses requests from other hosts or websites.
- Files are written only next to the exe, in `dist\data\`: `settings.ini`, `log.txt` (rotated at 512 KB), `dashboard-url.txt` and `dashboard-profile\` (the dashboard window's own Edge profile).
- The registry is touched only if you turn on **Start with Windows**, which writes `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\BetterAudioForWindows`.

**To remove it:** turn off *Start with Windows* if you enabled it, set any app you routed for Full mode back to *Default*, quit from the tray, and delete the folder.

## Test status

Checked so far:
- **Offline DSP checks** (`build_test.cmd`), all passing:
  - centre/left/diffuse/anti-phase/bass steering
  - Fill mode leaving the fronts alone
  - echo guards: in Fill mode no centre and no voice in the rears for every preset; no dialogue in the hall reflections; a voice mixed with ambience adds under 1 dB to the rears
  - clip safety of every preset at full scale
  - latency and centre alignment
  - natural bass: front + subwoofer sum flat within 1 dB from 35 to 250 Hz with small fronts, in phase at the crossover; polarity inversion; time alignment exact to the sample; rumble removed below the low limit; the Fill-mode subwoofer not held back by the analysis delay
  - room compensation: no change for the standard layout, delays aligned to the farthest speaker at 343 m/s, exact delay and level on the upmix and compare paths, click-free delay changes, settings round trip and rejection of malformed layouts
  - limiter: 0.002 % distortion on 40 Hz bass driven 5 dB into the subwoofer limit, no overshoot on sudden bursts
  - Bass Boost smooth through the crossover (within 0.2 dB of the intended shelf)
  - clock drift: five simulated minutes at ±300 ppm without running empty or full, and transparent to a 1 kHz tone
  - 7.1: fronts, centre and subwoofer untouched, surround power unchanged across four speakers
  - surround demo: constant power at every angle in 43 room layouts, each introduced speaker the loudest, peaks below −3 dBFS, no clicks on jumps or stop, no memory requests while playing, every sound file decoded bit for bit, damaged files refused
- **End-to-end on silent Steam virtual devices** (no sound on the real speakers): capture → upmix → output on both routes; 48,000 frames/s in and out; no underruns or resyncs once running. The output queue adapts in the first second, with at most 4 brief dropouts. DSP load is about 3 % of real time. An app and its child process playing together are captured once, not twice. A 7.1 stream opens and plays on a virtual device. In Full mode the Windows volume and mute of the silent output are followed to within 0.1 dB.
- **Dashboard**: own presets saved, updated, deleted and kept over a restart; clear messages when the app is closed or restarted; all five pages, live meters and spectrum, preset changes and saved settings. Room page: dragging and keyboard nudging of speakers and seat, room size, compensation on/off, reset, the layout saved and reloaded after a restart, and out-of-range values clamped by the engine. The new subwoofer controls reach the engine and are clamped, and a 0.1.x settings file gets its bass settings reset exactly once. The API refuses a wrong token, a foreign `Host` header and cross-site POSTs.

Not yet verified:
- How the upmix sounds on different real 5.1 systems. It ran on a Realtek 5.1 output with Edge, and the surround demo played there in full, both without dropouts, but there has been no systematic listening test yet.
- 7.1 on real hardware.
- Real 5.1 content in Full mode through a silent output that has 5.1 channels itself. All six channels should pass through. *Steam Streaming Speakers* set to stereo folds such content to stereo first.
- Hours-long Full mode sessions with a real sound card (clock drift was tested in simulation).
- Real YouTube and Crunchyroll streams. If Crunchyroll is not picked up in Auto mode, set its rule to **On** on the Apps page.

## Roadmap

- **7.1 on real hardware**: verify and tune the side and back surrounds, and place them separately on the Room page.
- Tuning from listening tests on real speakers.

Ideas and bug reports are welcome in the issues.

## Known limitations

- **7.1 is experimental.** On an output set to 7.1, side and back speakers share the rear channels (back pair 10 ms later). The Room page and meters treat each pair as one rear speaker.
- **Fill-mode delay**, as described above.
- Apps using exclusive-mode WASAPI or ASIO bypass the Windows mixer and cannot be captured.
- Needs Windows 10 build 20348 or later (Windows 11 recommended). Developed and tested on a Windows 11 Insider build (26320), where audio APIs can change.

## Command line

```
BetterAudioForWindows.exe [--no-dashboard] [--target <name part>] [--sink <name part>] [--port <n>] [--out71] [--dev]
```

| Option | Meaning |
|---|---|
| `--no-dashboard` | Start in the tray without opening the dashboard (used by Start with Windows). |
| `--target` | Output to upmix onto, matched by part of its name. Default: the default device if it has 6+ channels, else the first 6+ channel output. |
| `--sink` | Silent output for Full mode. Default: *Steam Streaming Speakers*. |
| `--port` | Dashboard port (default 47811, then the next free one). |
| `--out71` | Testing only: always open a 7.1 output stream. |
| `--dev` | Test copy that can run next to the installed one: its own instance lock, no tray icon, no hotkey. Settings and log go to the `data` folder next to that exe. Combine with `--no-dashboard` and `--target`/`--sink` pointing at silent outputs. |

## Building

Needs Visual Studio 2019 or newer with **Desktop development with C++** and Windows SDK 10.0.20348+. `tools\vsenv.cmd` finds the compiler through vswhere.

```
.\build.cmd         rem dist\BetterAudioForWindows.exe + dist\ui + dist\demo
.\package.cmd       rem build\release\BetterAudioForWindows-<version>-portable.zip from dist
.\build_test.cmd    rem offline DSP checks
.\build_spike.cmd   rem build\spike.exe and build\tone.exe diagnostics tools
```

Some cmd setups do not run scripts from the current folder by bare name, so keep the `.\`.

`build\spike.exe` is a small diagnostics tool:
- `tone <device> <secs>` plays a 440/660 Hz test tone.
- `sessions <device>` lists audio sessions.
- `capture <pid> <channels> <secs>` measures a process-loopback capture.

Use the silent Steam devices with it to avoid sound on the speakers.

`build\tone.exe "Steam Streaming Microphone" 6 10 0.1,0.1,0.2,0.1,0.05,0.05` plays a tone with one level per channel for end-to-end tests. It only accepts the silent Steam devices.

### Project layout

| Path | Contents |
|---|---|
| `src/dsp.h` | Header-only DSP: STFT upmixer, crossover/LFE, EQ, reflections, room compensation (`RoomLayout`, `ComputeRoom`), compressor, look-ahead limiters, drift resampler, 7.1 expander, presets and parameter table. |
| `src/demo.h` | Header-only surround demo: score and sound file readers (FLAC, WAV), panner, reverb, player. |
| `src/engine.*` | Device and session scanning, per-app capture threads, render and monitor threads, JSON state. |
| `src/server.*` | Localhost HTTP + Server-Sent Events server for the dashboard. |
| `src/main.cpp` | Tray icon, menu, hotkey, settings file, autostart, dashboard window. |
| `src/util.h` | Strings, JSON helpers, paths, log. |
| `ui/` | Dashboard (plain HTML/CSS/JS, no external resources). |
| `demo/` | Surround demo: `score.txt` (which sound is where, and when), its sounds and `MUSIC.txt` (source and licence). |
| `tests/` | `dsp_test.cpp` (offline checks), `spike.cpp` and `tone.cpp` (diagnostics). |
| `tools/vsenv.cmd` | Locates the MSVC environment. |
| `tools/make_demo_audio.*` | Cuts the demo sounds from the instrument tracks of the recording (needs ffmpeg). Only for changing the music. |
| `src/app.rc` | Exe icon and version information. |
| `assets/` | Logo (`logo.png`), square logo mark and `app.ico` (made from the logo). |

The version is `kVersion` in `src/main.cpp` and the version block in `src/app.rc`. Record changes in [CHANGELOG.md](CHANGELOG.md).

### How the upmix works

Each block of stereo is analysed in the frequency domain:
- FFT size 1024 (Full) or 512 (Fill), sqrt-Hann window, 75 % overlap.
- Time- and frequency-smoothed cross-spectra give a per-bin estimate of how centred, how diffuse and how anti-phase the sound is.
- Centred energy goes to the centre. Diffuse, uncorrelated ambience and anti-phase (matrix-encoded) content go to the rears. The front gain is reduced to keep total power constant.
- Bass is kept out of the centre and rears. With small front speakers the fronts get a 4th-order Linkwitz-Riley high-pass and the subwoofer the matching low-pass of their sum, so the two add up flat and in phase.

Time-domain stages then add:
- dialogue presence EQ
- bass shelf and punch (Bass Boost)
- subwoofer low limit, polarity and time alignment
- rear delay and high-cut
- early reflections (Cinema Hall)
- per-speaker room compensation (delay and level)
- optional night compression
- the safety limiters

## Sources

- Dolby Pro Logic II modes and controls (Panorama, Dimension, Center Width): [Dolby DP564 manual](https://www.manualsdir.com/manuals/76739/dolby-laboratories-dp564.html?page=36), [Samsung support: Dolby Pro Logic II modes](https://www.samsung.com/sg/support/tv-audio-video/how-to-use-dolby-pro-logic-2-mode-in-audio-setting/)
- Sony Digital Cinema Sound / Cinema Studio: [Sony Pro Audio story](https://www.sony.co.jp/en/Products/proaudio/en/story/story04.html), [Sony STR-DE1075 manual](https://www.manualsdir.com/manuals/445346/sony-str-de1075.html?page=27)
- Bass management, 80 Hz THX crossover, 120 Hz LFE: [Audioholics: Bass management](https://www.audioholics.com/subwoofer-setup/bass-management-the-right-stuff), [Audioholics: LFE crossover](https://audioholics.com/subwoofer-setup/setting-the-subwoofer-lfe-crossover-for-best-performance)
- Sony AV receiver setup (STR-DN1070 / STR-DN1080 help guides): [Speaker size (Large/Small)](https://helpguide.sony.net/ha/strdn107/v1/en/contents/TP0000960519.html), [Crossover frequency](https://helpguide.sony.net/ha/strdn107/v1/en/contents/TP0000960520.html), [LFE Time Alignment](https://helpguide.sony.net/ha/strdn107/v1/en/contents/TP0000964130.html), [Subwoofer Low Pass Filter](https://helpguide.sony.net/ha/strdn108/v1/en/contents/TP0001221398.html)
- KEF, large or small speaker settings with a subwoofer: [KEF blog](https://us.kef.com/blogs/news/large-or-small-setting-your-av-receiver-for-your-speakers)
- Harman bass shelf: [Crutchfield visits Harman](https://www.crutchfield.com/S-DxrAFq0HpTW/learn/crutchfield-visits-harman.html)
- Upmix method: C. Avendano & J.-M. Jot, "A frequency-domain approach to multichannel upmix", JAES 2004.
- Windows process loopback: [AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS](https://learn.microsoft.com/en-us/windows/win32/api/audioclientactivationparams/ns-audioclientactivationparams-audioclient_process_loopback_params)
- Surround demo music: [New Sunrise by nene](https://opengameart.org/content/new-sunrise), CC0 1.0. The chimes, held notes, whooshes and subwoofer line were made for the demo.
- UI: [Argus design principles](https://argustask.com/en/docs/design/)

Dolby, Pro Logic, Sony, Digital Cinema Sound, THX, Harman, KEF, PlayStation and Xbox are trademarks of their owners. BetterAudioForWindows is not affiliated with any of them.

## License

[MIT](LICENSE) © 2026 brucegrapes. You may use, copy, change and share BetterAudioForWindows, also in commercial or closed-source software, as long as the copyright notice and the license text come with it. It comes without any warranty.
