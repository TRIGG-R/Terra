# TERRA

A granular sampler for the TrimUI Brick Pro, inspired by the Tasty Chips GR-2. Four layers, each a grain cloud over a sample. Record sounds with the built-in microphone, then **walk through them**: every sample becomes a textured spectral terrain.

![TERRA, the active sound as a terrain](docs/terrain.png)

![TERRA, walking the sound map](docs/terrain2.png)

## The idea

- **The sound is a landscape.** Time runs left to right, pitch runs into the distance, energy is height. The camera turns slowly around you.
- **The left stick walks the map.** Moving across it changes the playback position and the pitch. The orange corridor is the window the grains are sprayed from.
- **Effects are part of the scene.** Delay repeats the terrain texture, reverb is a cloud of smoke, and the filter cutoff shapes the smoke.
- **Recording is the same view.** The terrain grows live while you record.

## Controls

| | |
|---|---|
| Left stick | walk the terrain (position and pitch, L2 = continuous pitch) |
| Right stick | X = grain size, Y = density |
| L1 / R1 | previous / next layer |
| D-pad | up/down = parameter, left/right = adjust (L2 fine, R2 coarse) |
| A | layer on / off |
| B (hold) | record from the microphone into a new sample |
| X | next sample (Select+X previous) |
| Select+B twice | delete the sample and its file |
| Y | gesture: record the stick path, press again to loop it, again to clear |
| Start | randomize the layer |
| R2 (hold) | density burst |
| Menu | hide parameters, full stage |
| Select + D-pad | up/down = master volume, left/right = tone |
| L3 or Select+Menu | setup page |
| Select+Start | quit |

## Setup page

![Setup page](docs/setup.png)

- **Audio device:** the internal output or a USB audio card, with its channel count.
- **Layer outputs:** each layer goes to the main mix, a stereo pair (`OUT 3 + 4`) or a single output (`OUT 5`). A routed layer leaves the main mix. Press A on a row for a test sound.
- **MIDI channel per layer:** off or 1 to 16.
- **MIDI mode:** `TRACKS` (one channel per layer) or `MPE`, with the layer that receives the notes and the pitch bend range. Per-note bend, pressure and slide are supported. Held notes make a chord cloud.
- **MIDI inputs:** the detected USB controllers.

Settings are saved in `setup.txt`, parameters in `state3.txt`.

## Samples

48 kHz mono WAV files in `/mnt/SDCARD/Recordings/GRAIN/` (up to 24, 20 s each). Four starter samples are generated on first run.

## Build

```
make            # Mac build for testing
make shot       # BMP screenshot (hidden window)
make arm64      # cross build in Docker (ubuntu:20.04, arm64)
make deploy     # copy to Tools/tg5040/TERRA.pak over SSH
```

The renderer is OpenGL ES 2 loaded at run time. If it cannot start, `launch.sh` falls back to `legacy/grain-sdl.elf` (the older SDL renderer).

## Not verified on hardware

Microphone level, USB card routing, real MIDI controllers, frame rate on the console.
