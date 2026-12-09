# Neo View

![Neo View displaying a test pattern](share/preview.png)

Neo View displays the Elgato Game Capture Neo on the Linux desktop with fullscreen video and local audio. Connect the PS5 to HDMI IN and the Neo to a USB 3 port. Start Neo View from the app launcher. If OBS or another camera app already owns the capture device, release it there and press **Start**.

| Key | Action |
| --- | --- |
| F, F11, double-click video | Toggle fullscreen |
| Esc | Dismiss shortcuts or leave fullscreen |
| Space | Start or stop capture |
| M | Toggle mute |
| ? | Show shortcuts |
| Q | Quit |

The app requests 1080p60 NV12 directly from V4L2. The GStreamer sink and the GUI handoff each keep at most one pending frame. Qt receives the NV12 planes and converts them during rendering. Audio uses the matching Neo input through PipeWire's PulseAudio interface and plays on the default output. The app runs without elevated privileges.

Actual controller-to-screen delay depends on the Neo, USB, compositor and display. To compare apps, switch between them and film the same controller action and screen together with a high-frame-rate camera. The HDMI OUT port provides the direct hardware path to an external display.

## Build and test on Omarchy

Build dependencies are CMake, a C++ compiler, Qt 6 Base, Declarative and Multimedia, pkg-config, GStreamer 1.28 or later, and GStreamer Base libraries. Video and audio capture also use `gst-plugins-good`, `gst-plugins-base`, `libpulse` and a running PipeWire or PulseAudio session. Install Qt SVG and Wayland support for the Omarchy desktop.

```sh
bin/test
cmake --install build --prefix ~/.local
```

`neoview --demo` shows a test pattern. With the Neo connected and other capture apps stopped, `NEOVIEW_TEST_HARDWARE=1 bin/test` also checks capture and audio startup on the physical device.
