# Vetra

![Vetra displaying a test pattern](share/preview.png)

Vetra is a Linux desktop viewer and recorder for the Elgato Game Capture Neo. It has been tested on Omarchy with the Neo and a PlayStation 5. Over USB, the Neo captures up to 1080p at 60 FPS. The optional 120 FPS preview uses generated intermediate frames. Recordings use the original capture. Connect the PS5 to HDMI IN and the Neo to a USB 3 port. Start Vetra from the app launcher. If OBS or another camera app already owns the capture device, release it there and press **Start**.

| Key | Action |
| --- | --- |
| F, F11, double-click video | Toggle fullscreen |
| Esc | Dismiss shortcuts or leave fullscreen |
| Space | Start or stop capture |
| M | Toggle mute |
| R | Start or stop recording |
| G | Toggle 120 FPS interpolation |
| I | Toggle fullscreen metrics |
| S | Toggle detail enhancement |
| ? | Show shortcuts |
| Q | Quit |

To record, press **Record** or **R**. Press it again to finish the file. Recordings are saved as Matroska files in the **Vetra** folder inside your system’s Videos directory. They contain the original 1080p60 capture and the Neo’s audio when available. Preview interpolation, sharpness, and local mute affect playback only. Recording uses H.264 hardware encoding if GStreamer exposes NVENC, and Motion JPEG otherwise.

The app requests 1080p60 NV12 directly from V4L2. In direct mode, the GStreamer sink and GUI handoff each keep at most one pending frame. Qt receives the NV12 planes and converts them during rendering. Audio uses the matching Neo input through PipeWire's PulseAudio interface and plays on the default output. The app runs without elevated privileges.

The **Video** menu offers two independent effects:

- **120 FPS interpolation** estimates motion between consecutive capture frames and inserts a synthetic midpoint. The Neo still captures up to 60 FPS. Interpolation holds one input frame (about 17 ms at 60 FPS) and skips midpoints on scene cuts, gaps, or missed deadlines. Fast motion, particle effects and HUD elements can show interpolation artifacts.
- **Enhance detail** uses a GPU shader for contrast-limited sharpening and bicubic upscaling when the output area is larger than the capture. Choose Low, Medium, or High under **Video → Sharpness strength**. With Qt's software renderer it uses a lightweight luma sharpening filter. These are spatial filters independent of DLSS.

The fullscreen overlay, toggled with **I** or the Video menu, measures capture callbacks, distinct game frames queued for presentation by Qt, and the average time between the two over a half-second sample. Generated frames use the midpoint of the arrival times of their two source frames as their reference. This measurement excludes delay before arrival at Vetra and time after Qt queues the rendered frame.

The windowed FPS counter measures submissions to the Qt video sink. Actual presentation also depends on the compositor and display refresh rate. To compare modes, open the same scene on a monitor capable of at least 120 Hz and toggle **G** and **S** independently.

Actual controller-to-screen delay depends on the Neo, USB, compositor and display. To compare apps, switch between them and film the same controller action and screen together with a high-frame-rate camera. The HDMI OUT port provides the direct hardware path to an external display.

## Install from source on Arch Linux or Omarchy

Install the dependencies on an up-to-date Arch Linux or Omarchy system. The build requires GStreamer 1.28 or later. The tests use `ffprobe` from `ffmpeg` and run with a synthetic video source by default.

```sh
sudo pacman -S --needed git base-devel cmake dbus ffmpeg libpulse ttf-dejavu \
  qt6-base qt6-declarative qt6-multimedia qt6-shadertools qt6-svg qt6-wayland \
  gstreamer gst-plugins-base gst-plugins-base-libs gst-plugins-good
git clone https://github.com/asolanorr/vetra.git
cd vetra
```

Vetra uses your existing PipeWire (with PulseAudio compatibility) or PulseAudio session for sound.

```sh
bin/test
cmake --install build --prefix ~/.local
```

`vetra --demo` shows a test pattern. Use `vetra --smooth --enhance --metrics` to start with both effects and log changes in submitted FPS. With the Neo connected and other capture apps stopped, `VETRA_TEST_HARDWARE=1 bin/test` also checks capture and audio startup on the physical device.

## License

Vetra is licensed under the [MIT License](LICENSE).
