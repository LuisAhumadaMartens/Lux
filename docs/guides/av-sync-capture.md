# Measure A/V sync with an iPhone

The 60-second marker stream contains 600 paired flashes and beeps. This procedure measures
the time between the picture on the display and the sound at the phone. Use it to investigate
sync on a real output. The release gate requires the ten-minute capture and measurement
procedure in [ADR-0024](../adr/0024-media-clock-and-av-sync.md#sync-tolerance-and-measurement).

## Record the playback

1. Set the iPhone camera to 240 fps under **Settings > Camera > Record Slo-mo** and use
   **Slo-mo** in Camera. Place the phone on a fixed support. Frame the display so that the
   centre of the picture is legible and free of glare. Turn off room lights that produce
   visible flicker in the recording.
2. Select the Mac's built-in speakers or a wired audio output. Record the Mac model, display
   and refresh rate, audio route, iPhone model, browser or Lux revision, and playback rate.
3. For web playback, open the [marker preset](https://lux.cat/demo/?preset=av-markers) in Safari
   or Chromium. For the capture of MPEG-TS transmuxing into Media Source Extensions, open
   the [MPEG-TS marker preset](https://lux.cat/demo/?preset=av-markers-ts). Use the
   [switch preset](https://lux.cat/demo/?preset=av-markers-switch) for a separate capture of
   the transition at 30 seconds of media time.
4. For desktop playback on macOS, [build the command-line player with the desktop UI](lux-cli.md#build-it).
   From the repository root, run this command after starting the phone recording.

   ```sh
   build/release/antumbra/apps/lux-cli/lux-cli --fullscreen https://lux.cat/demo/media/av-markers/index.m3u8
   ```

5. Record the whole clip, with sound on and a few seconds before the first flash and after
   the last beep. For web playback, enter full screen, start recording, and press Play.
   For rate comparisons, set **Settings > Speed** to 0.5× or 2×, then rewind to the
   start and record a separate uninterrupted run at each rate. The expected capture lengths
   are about 120 seconds at 0.5×, 60 seconds at 1× and 30 seconds at 2×.
6. Transfer the unmodified original movie to the Mac. For example, in Photos choose
   **File > Export > Export Unmodified Original**. Keep the original frame timestamps and
   audio track. Use those files throughout the procedure.

## Measure camera offset with a pen tap

Record a separate clip in the same camera mode and position. Tap a pen against a hard surface
five times, about a second apart. Put the contact point in view near the same image row as
the flash and at approximately the same distance from the phone as the speaker. Keep the
lighting and camera settings the same.

With FFmpeg installed, extract the frames and audio peak levels to find each contact and click.
Both commands preserve the original timestamps. Run them from the directory holding the
exported calibration clip, here named `taps.mov`.

```sh
mkdir -p taps
ffmpeg -copyts -i taps.mov -an -vf showinfo -fps_mode passthrough taps/frame-%06d.png 2>taps/frames.log
ffmpeg -copyts -i taps.mov -vn -af 'aresample=48000,asetnsamples=n=48:p=0,astats=metadata=1:reset=1,ametadata=print:key=lavfi.astats.Overall.Peak_level' -f null - 2>taps/audio.log
```

For each tap, find the first picture showing contact. Look up its `pts_time` in
`taps/frames.log`. For example, `frame-000001.png` corresponds to `n: 0`. In
`taps/audio.log`, use the `pts_time` of the first audio window showing the corresponding
sharp rise in the background level. Subtract the audio time from the picture time and multiply
by 1000 to get milliseconds. Use the median of the five offsets as the camera offset.

Use a conservative uncertainty in milliseconds. Add the largest absolute difference from
the median, the camera frame interval of about 4.17 ms, the 1 ms audio window, and any
uncertainty from the difference in sound travel distances. If the tap and
speaker positions differ appreciably in distance from the phone, repeat the calibration
with them at matching distances.

## Analyse the recording

Identify a small rectangle inside the marker patch at the centre of the photographed picture. Choose
a dark area that turns white only during a flash and stays clear of player controls. Use pixel
coordinates in the exported video's displayed orientation. For example, extract a frame to
find the rectangle in an image viewer.

```sh
ffmpeg -ss 5 -i playback.mov -frames:v 1 playback-frame.png
```

Run the importer from the repository root. Substitute the measured offset and uncertainty,
and your rectangle in `width:height:x:y` order. The numbers below illustrate the arguments.
Add `--playback-rate 0.5` or `--playback-rate 2` for a run made at that speed. The importer
uses the recording's timestamps for the offset and the speed for the plot's approximate
media times.

```sh
python3 tools/av_sync/import_phone.py playback.mov capture.json --roi 40:40:120:100 --offset-ms 2.5 --uncertainty-ms 7
python3 tools/av_sync/av_sync.py analyse capture.json --expected-markers 600 --json report.json --plot report.svg
```

Check that there are 600 matched markers. If the counts differ, inspect the crop, sound level,
and the start and end of the recording. The analyser's `--flash-threshold` and
`--beep-threshold` options adjust its detection thresholds when the capture needs it.
Check `median_offset_ms`, `p95_absolute_offset_ms`, `maximum_absolute_offset_ms` and
`capture_uncertainty_ms` in `report.json`. The analyser subtracts the supplied camera offset
from each picture-minus-sound measurement. A positive result means the sound leads the picture.
Use the plot to inspect drift and any change near the switch, allowing for the recorded time
before playback began. Keep the original recordings, the calibration readings, the report
and plot together with the playback details.

## Preview the presets locally

Build the `wasm-release` bindings, then run these commands from the repository root with FFmpeg installed.

```sh
node tools/site/demo/build.mjs --output build/av-marker-site/demo --engine build/wasm-release/web
python3 tools/av_sync/generate_demo.py build/av-marker-site/demo/media/av-markers
python3 -m http.server --bind 127.0.0.1 --directory build/av-marker-site 8000
```

Open `http://127.0.0.1:8000/demo/?preset=av-markers` for the fragmented MP4 stream or
`http://127.0.0.1:8000/demo/?preset=av-markers-ts` for the MPEG-TS stream.
