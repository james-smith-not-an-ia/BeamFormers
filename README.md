# BeamFormers

[![CI](https://github.com/james-smith-not-an-ia/BeamFormers/actions/workflows/ci.yml/badge.svg)](https://github.com/james-smith-not-an-ia/BeamFormers/actions/workflows/ci.yml)

Explore how arrays of ultrasound transducers form images: in a plane, in a volume, and in a volume that changes with time.
The echoes are simulated and the images are formed by Vulkan compute shaders while you move the controls, under an interface
of glass.

![Plane waves compounded over cysts in speckle, with the channel data](docs/images/plane-waves.jpg)
![A matrix of 144 elements forms a volume](docs/images/matrix.jpg)
![A stone, its echo and its shadow](docs/images/shadow.jpg)

- **Probes.** Linear and convex arrays, a ring around the medium, a matrix, a sparse spiral: number of elements, pitch,
  frequency, bandwidth, radius, and an aberrating layer that delays each element differently.
- **Transmits.** Tilted plane waves, diverging waves from virtual sources, or one element at a time (synthetic aperture),
  compounded coherently. The image appears from the first transmit and gets better with each one.
- **Media, phantoms, obstacles.** Sound speed, attenuation, noise, a tank with echoing walls; points, wires, cysts in
  speckle, a vessel with flow, a beating shell, rising bubbles; a sphere, ribs or a plate that stop the sound and cast a
  shadow.
- **An echo simulator.** A transponder that answers each pulse after a delay, as many times as you like: the ghost targets
  it makes are placed where the delays say.
- **Five beamformers**, switched with one key: delay and sum (DAS), delay multiply and sum (DMAS), coherence factor (CF),
  phase coherence factor (PCF) and short-lag spatial coherence (SLSC); five apodization windows, the f-number, and a
  deliberate error on the sound speed.
- **2D, 3D, 3D + time.** A plane with its wavefronts, a volume rendered translucent or by its brightest echo, and a volume
  formed again at each moment of what moves.
- **Real glass.** The panels blur the scene behind them. They are drawn by the engine, in the frame of the image, from an
  interface written in plain HTML, CSS and JavaScript, in English and in French.
- **One native window.** The interface is [WebFront](https://github.com/BareNative/WebFront) 1.7.0's: a transparent page
  that WebKitGTK draws over the Vulkan image, in a GTK window. No browser is downloaded, shipped or opened.
- **C++23 modules throughout**, `import std;` included, compiled through
  [cppmcache](https://github.com/ambroise-leclerc/cppmcache).

## Build

BeamFormers runs on Linux, under Wayland or X11, with any Vulkan 1.1 driver. You need:

- GCC 16.1 or later, CMake 4.2 or later, Ninja;
- `glslc`, the headers of Vulkan, and WebKitGTK 6, which draws the interface. On Ubuntu 24.04 or later and Debian 13 or later:

```sh
sudo apt install ninja-build glslc libvulkan-dev pkg-config libwebkitgtk-6.0-dev
```

```sh
cmake -S . -B build -G Ninja
cmake --build build
build/bin/beamformers
```

The first configuration downloads the sources of WebFront and its own dependencies, and cppmcache. Set `CPM_SOURCE_CACHE` to a
folder to keep them between builds. When WebKitGTK is missing, the configuration stops and says what to install.

| Option of CMake | |
|---|---|
| `-DBEAMFORMERS_BUILD_APP=OFF` | the acoustic core and its tests only: no Vulkan, no WebFront |
| `-DBEAMFORMERS_ENABLE_CACHE=OFF` | compile without cppmcache |
| `-DBEAMFORMERS_NATIVE_ARCH=ON` | optimise the CPU side for this machine |
| `-DCPM_WebFront_SOURCE=<path>` | use a local checkout of WebFront |

## Use

| | |
|---|---|
| Drag | move the plane, turn the volume |
| Wheel | zoom about the pointer |
| Wheel over a slider, double click on it | change it finely (finer with Shift), put it back |
| Space | play or pause what moves |
| `B` | next beamformer |
| Page Up, Page Down | previous or next scene |
| `R`, `S`, `H`, `F` | the whole view, save a PNG in `Pictures/BeamFormers`, hide the interface, full screen |

```
beamformers --open ring                       start on a scene
beamformers --set algorithm=2 --set map=1     change settings by their key
beamformers --no-ui --shot image.png          draw without any window, nor display
beamformers --verify                          compare the shaders with the reference, scene by scene
beamformers --help
```

## How it works

```
src/core      the acoustics, in portable C++23: probes, pulses, transmits, phantoms, obstacles, the reference simulator and
              the reference beamformers, the scenes and their settings. No dependency; tested alone.
shaders       simulate.comp   the echoes each element receives, in baseband (I and Q)
              beamform.comp   the five beamformers, over a plane or a volume
              view.comp       the plane with its overlays, the volume by ray marching, the channel data
              blur.comp, compose.frag   the glass
src/engine    the Vulkan device and the thread that decides what each frame is made of
src/app       the window (WebFront) and the command line
ui            the page
```

**The model.** Echoes are those of point scatterers, each one scattering once: the transmit wavefront is ideal (a plane, or
a sphere around a source), every element receives with its directivity, the amplitude falls with the distance and with the
attenuation of the medium, and an obstacle removes the paths it cuts. The signal of each channel is kept in baseband,
sampled at twice the centre frequency, under a Gaussian envelope set by the bandwidth.

**The frame.** A change of the probe, the medium or the phantom simulates the echoes again, a few transmits per frame; a
change of the beamformer only forms the image again; a change of the display only draws it again. Each time, a draft is
formed at a size the device affords in 16 ms, then the image at full size, some slabs per frame. The window stays as fluid
on a laptop as on a workstation; only the time to the finished image differs.

**The reference.** `src/core` holds the same simulator and the same beamformers on the processor, in double precision.
`beamformers --verify` forms every scene on the device and compares it with the reference at points drawn at random: on
Mesa's software driver they agree within 0.04 dB. The continuous integration runs this, the tests of the core, and shows
the window under X11 and under Wayland.

## Limits

- This is a tool to understand and to design, not a validated acoustic simulator: no diffraction of the transmit by the
  aperture, no multiple scattering, no refraction, no nonlinearity, no element cross-talk. Obstacles stop sound; they do not
  bend it.
- Short-lag spatial coherence needs rows of elements: on the spiral it falls back to delay and sum.
- It has been run so far on Mesa's software Vulkan driver (llvmpipe) only, where the finished image of a plane takes about a
  second and that of a volume a few seconds. The timings on a graphics processor are not measured yet.
- Linux only. The core builds anywhere a C++23 compiler with modules does.

## Licence

MIT, see [LICENSE](LICENSE). The software BeamFormers uses is listed in [THIRD_PARTY.md](THIRD_PARTY.md).
