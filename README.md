# Spectrogram

A real-time spectrogram plugin (VST3 / AU / Standalone) written in C++20 with [JUCE](https://juce.com).
Audio passes through untouched; the picture shows pitch against time, with loudness as colour.

![The spectrogram with SHARP on, showing a generated test piece](docs/screenshot.png)

## Features

- **FFT analysis** from 512 to 16384 points, with a Hann or Blackman-Harris window
- **SHARP mode**: time-frequency reassignment, so pitched notes stay thin and drum hits stay crisp in the same picture
- **Frequency scales**: Log (octaves), Mel and ERB (closer to how we hear) and Linear
- **Scroll or Wipe**: Wipe sweeps a playhead over the old picture and can lock to the host's bars, so each pass lines up
- **Inputs**: Mid, Side, Left or Right
- **Live controls on frozen audio**: level range, tilt (0–6 dB per octave), zoom, scale and six colour maps all
  re-colour the picture instantly, even while it's frozen
- **Readout**: hover for frequency, note and cents, level and age
- **Freeze, Reset and PNG export**; Space and the host's transport freeze the picture

## How it works

```
audio thread → AudioTap (lock-free FIFOs) → analysis thread → column store → view
```

- **The audio thread only copies samples** into single-producer / single-consumer FIFOs, and only while the window
  is open. It never allocates, locks or waits, so the plugin can't cause dropouts. A closed spectrogram costs nothing.
- **Analysis runs on its own thread.** SHARP does three FFTs per frame (the plain one plus a time-weighted and a
  derivative window) to work out where each bin's energy really sits, then moves it there.
- **History is stored on a fixed grid** (375 columns a second, 2048 log-spaced rows, one byte per cell). The picture
  is painted from it, which is why scale, range, zoom and colours apply instantly, even when frozen.
- **The picture is drawn in 256 px tiles**, which cut the time spent painting to about a third.

Source layout:

| Folder | What |
|---|---|
| `Source/dsp` | `AudioTap` (audio → analysis hand-off), `Analyser` (FFT, reassignment, column store), `FreqScale` |
| `Source/ui` | `SpectrogramView` (tiles, zoom, readout), look and feel |
| `Source/tests` | the test runner, benchmark and snapshot tool |

## Tests

`Tests/SpectrogramTests.jucer` builds a console app that runs the real plugin on generated signals: 1262 checks
covering levels in dBFS, pitch accuracy, click timing, sample rates, setting changes, freeze, reopening the editor
and mouse gestures. It also has a CPU benchmark (`bench`) and renders screenshots (`snapshot out.png sharp=1`).

## Building

Needs macOS, Xcode and JUCE 9 (with its Projucer).

1. The look is shared with my other plugins: this project includes `../Design/Code/MangrooveStyle.h`, so that file must
   sit in a `Design` folder (the Mangroove design repo) next to this repo's folder.
2. Open `Spectrogram.jucer` in the Projucer, set the JUCE modules path, and save. This writes `Builds/` and
   `JuceLibraryCode/`.
3. Build:

```bash
xcodebuild -project Builds/MacOSX/Spectrogram.xcodeproj -scheme "Spectrogram - All" -configuration Release
```

Tests: do the same with `Tests/SpectrogramTests.jucer`, then run `Tests/Builds/MacOSX/build/Release/SpectrogramTests`.

## Status

Builds and passes `auval` on macOS (Apple Silicon). Not yet tested across DAWs; Windows builds are planned.

## Licence

My code is under the [MIT licence](LICENSE). The bundled fonts (Inter, JetBrains Mono) are under the SIL Open Font
License. JUCE is licensed separately by its authors.
