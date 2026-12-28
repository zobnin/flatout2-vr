# Building and debugging FlatOut 2 VR

See the [project README](../README.md) for supported game files, headset installation, Touch controls and VR settings.

## Build on Linux

Install Git, curl, unzip, Python 3 with venv and pip, JDK 17, Android SDK platform 36, NDK 29.0.14206865, CMake 3.22.1 and platform-tools. Set `ANDROID_HOME` or put the SDK path in `quest/local.properties` as `sdk.dir=/path/to/sdk`. Run commands from the repository root.

1. Copy the [files for your Steam or GOG edition](../README.md#supported-game-files) into `work/gamedata/`. Put `FlatOut2.exe` and the 32-bit `d3dx9_30.dll` directly in that directory. If you have the GOG 1.0 (26697) offline installer, keep its EXE and BIN together and extract the build inputs with innoextract and 7-Zip.

   ```sh
   innoextract -s -d work/gamedata -I FlatOut2.exe -I filesystem -I patch \
     -I fo2a.bfs -I fo2b.bfs -I fo2c.bfs -I patch1.bfs \
     -I __redist/DirectX/Apr2006_d3dx9_30_x86.cab "/path/to/setup_flatout_2_1.0_(26697).exe"
   7z e -owork/gamedata work/gamedata/__redist/DirectX/Apr2006_d3dx9_30_x86.cab d3dx9_30.dll
   ```

2. Prepare the pinned pcrecomp and NFSU2 SDK sources, Python environment and Khronos OpenXR Android loader. Translate the game and D3DX into C. The translator checks the input versions by MD5. It accepts the GOG executable `40078c35de1366488d7c3dc761008cd4` or Steam executable `1f8cae2b47276ca134750ba438aa35ca` and the DLL `e415862612e65f10d7d888443ecd7594`.

   ```sh
   quest/tools/prepare.sh
   work/venv/bin/python quest/tools/lift.py
   ```

   The translation step generates the executable profile and switch tables in `work/gen/` from your copy of the game. Keep your local `work/` directory private. It contains your game files and generated code.

3. Build the APK. For changes to the native runtime or renderer, repeat only this step and install the APK again. After changing the game executable, `config/hooks.txt`, `quest/tools/hooks.txt` or the translation scripts, rerun `work/venv/bin/python quest/tools/lift.py` first.

   ```sh
   (cd quest && ./gradlew :app:assembleDebug)
   ```

4. Enable developer mode and authorize USB debugging. Select the Quest from `adb devices -l`. To install the APK and use the headset importer, run

   ```sh
   adb -s DEVICE_SERIAL install -r quest/app/build/outputs/apk/debug/app-debug.apk
   ```

   For [on-device import](../README.md#install-on-quest), open **FlatOut 2 VR** on the headset. To deploy directly from the build machine instead, the helper below installs the APK in place, copies the game files, checks SHA-256 hashes and starts the game.

   ```sh
   quest/tools/install.sh DEVICE_SERIAL
   ```

The helper leaves `gamedata/Savegame` alone. Use the [headset installer to switch editions](../README.md#updates-and-saves) so it can remove archives from the previous edition.

## APK updates

For the [startup updater](../README.md#updates-and-saves), publish a stable GitHub release tagged `vX.Y.Z` with `FlatOut2-VR-vX.Y.Z-arm64-v8a.apk` and its matching `.apk.sha256` file. Set `versionName` to `X.Y.Z`, increase `versionCode` and keep the release signing key. The app checks the download against GitHub’s SHA-256 digest, falling back to the checksum file when the digest is absent. It verifies the package, version and signing certificate before handing the APK to Android.

Run `(cd quest && ./gradlew :app:testDebugUnitTest)` for offline tests of release selection, cancellation and download integrity. To test the system prompt, launch an older release build signed with the same key on Quest. Use `adb -s DEVICE_SERIAL logcat -s FO2Update` for diagnostics.

## Multiplayer

The Winsock bridge redirects the game's `gamespy.com` and `openspy.net` lookups to [RenwSpy](https://github.com/dead-game-entrepreneurs/renwspy). This leaves the original EXE, the headset's DNS settings and LAN discovery unchanged.

To override the default, put a single line in `Android/data/io.github.flatout2.quest/files/online-server.cfg` and restart the game. Delete the file to return to RenwSpy.

| File contents | Effect |
|---|---|
| A domain such as `games.example.org` | Replace the original domain and keep the service subdomains. The server must implement the GameSpy services used by FlatOut 2. |
| An IPv4 address | Send all GameSpy lookups to one host. Use this for a server that runs all services on one address. |
| `off` | Hide both online entries. LAN and Party Mode remain available. |

An empty or malformed file also disables online play. Use a domain without a URL scheme, port or path. Look for `Invalid online-server.cfg` in `FO2VR` if the online entries disappear.

**Online (PC)** uses `flatout2pc` and **Online (Zoom Platform)** uses `flatout2zp`. RenwSpy uses `natneg1.renwspy.com` and `natneg2.renwspy.com` for both IDs. The game checks both names before it can list rooms. The per-game `natneg2` hostname does not resolve on RenwSpy.

Run `bash quest/tests/run.sh` for offline routing and configuration tests. For diagnostics, filter `adb logcat -s NFSU2 FO2VR` for `OpenSpy catalog`, `gethostbyname` and `Winsock: connect`. Expect the availability check on UDP 27900 and the room list on TCP 28910. To verify a race, have two players on separate networks join the same room, finish an event and return to the lobby.

## Touch button prompts

The Quest bridge recognizes the original `pc_buttons` texture by its DXT3 data. It draws the Touch icons in the same sprite rectangles for menu hints, dialogs and inline prompts. A paired keyboard restores the original pixels from the compressed copy. Modded textures with different data are left alone. The game files and translated captions stay unchanged.

On the profile screen check that **A** selects and **X** opens the delete confirmation. Cancel with **B**. In **Configure Controls**, the left Menu button (☰) cancels a pending assignment, leaving B available to bind. LS and RS mean stick clicks, LG and RG mean grips, and LT and RT mean triggers.

The PC game uses the same sprite for two different controls. At the start of **High Jump**, check for **A** beside Start Stunt and **RG** beside Launch. Nudge and the Skip action in **Stone Skipping** also follow the Nitro / Driver Launch binding. In a race, the reset prompt uses the separate Reset binding (**Y** by default). Reassign either control and check both modes again. Start dialogs should keep their button when the caption wraps to a second line.

## Touch vibration

FlatOut 2 counts the steering axis as a DirectInput force actuator at `0x5614E0`. Its impact routine at `0x55BF10` combines nearby hits and plays a 150 ms square wave with a 75 ms period. The Quest adapter accepts that effect and applies the game's Force Level gain. OpenXR sends the remaining duration to both hands and cancels the pulse on pause or focus loss. The wheel's centring, steering resistance and continuous road effects are excluded.

Run `bash quest/tests/run.sh` to check the DirectInput calls and pulse timing. On the headset, enable **Options → Controller Options → Force Feedback**, compare a glancing hit with a head-on collision, then repeat with Force Level at zero. Check that resuming a paused race does not replay the last impact.

## Display presets

The main menu and pause menu share the same [VR display settings](../README.md#vr-display-settings). The headset applies changes when you leave the menu and saves them in `files/vr-display.cfg` alongside the game directory. Saved choices take precedence over device defaults. If the headset rejects a resolution or rate, the previous settings stay active. Look for `Saved VR settings` in `FO2VR`.

The fifth field of `vr-display.cfg` controls **Race HUD**. Older files default to On. With it off, the player HUD draw at `0x477EDF` takes the game's existing no-HUD branch on the grid and during the race. The countdown has its own draw at `0x495620`. Pause during the countdown, turn **Race HUD** off and resume. The gauges should disappear immediately while the countdown continues. Check the finish and stunt results, then verify that the HUD can be turned back on from **VR Display**.

| Per eye | Preset |
|---|---|
| 1280 × 960 | |
| 1600 × 1200 | |
| 1920 × 1440 | |
| 2048 × 1536 | Fallback for unrecognized models |
| 1832 × 1920 | Quest 2 default |
| 2064 × 2208 | Quest 3 default |

The two named presets match [Meta's physical display dimensions](https://developers.meta.com/vr/essentials/render-scale/). The refresh slider lists rates reported through [OpenXR](https://developers.meta.com/vr/documentation/native/android/mobile-display-refresh-rate/) up to 120 Hz, with 72 Hz as the default. The `Display active` log shows the headset's current rate. The game may deliver fewer frames per second. If the refresh extension is unavailable, the headset manages the rate.

## Rendering and diagnostics

### Stereo rendering

Menus use a fixed 4:3 OpenXR quad two metres ahead. The GL thread draws directly into an OpenXR texture array at the selected per-eye resolution. The menu uses layer zero. During a race with valid tracking, GL_OVR_multiview2 draws both layers together with separate depth and stencil storage for each eye. If the device lacks the extension or a shader pair cannot link in multiview, the renderer draws each eye separately into the same array. The game keeps a logical 2048 × 1536 display. The renderer maps viewports and scissor rectangles to the selected swapchain dimensions and resizes the depth and stencil layers between frames. On startup the app updates the display mode in an existing `Savegame/device.cfg` so the game can retain its other graphics settings. A vertex shader transform uses each eye's predicted pose and asymmetric field of view. Offscreen targets remain shared. The compositor receives the pose associated with each rendered frame. Projection and HUD detection are heuristic and may produce missing geometry or misaligned effects. This build skips video playback.

### Visibility and camera position

For a single race viewport, the port rotates the game's camera before visibility tests and covers the combined eye fields of view with a six-degree margin on each edge. It builds the far culling plane directly from the camera position and direction. Both world visibility passes get a 12.5% distance margin without changing fog or the projection. The port restores the original camera after drawing the scene. The render thread receives the rotation alongside the draw commands and compensates for it in the per-eye projection. Head translation and eye separation stay in the shader. Menus and the HUD keep their own transforms. Look for `Using stable far plane for tracked scenery` under `FO2VR` when entering a race. Test visibility by turning left, right and back while stationary and watching for gaps and flicker on the track.

The sky dome uses the tracked frustum and an eye transform without translation. Sky geometry is clipped halfway between the depth planes with depth testing and writes disabled, so it can span the eye plane without competing with distant scenery.

FlatOut draws the moon and sun as screen rectangles after the sky dome. At `0x596887` the port gives this draw a square field of view centred on the track's `FlarePosition`. The texture spans the angle specified by `GlowSize` (8° for the moon), with its top aligned to world up. Each eye projects the same four directions at infinity. To check on Quest, stop with the moon in view, tilt your head and turn until the moon reaches the edge of your vision. It should stay round and keep the same apparent size.

The original game hides the wheels when the camera-scaled distance exceeds 50. On Quest, distant cars keep their last visible tire mesh. Body detail, tire shadows and overall draw distance follow their existing rules.

FlatOut 2 aligns leaf clusters and distant tree sprites with the camera's horizontal viewing direction. Before each vertex buffer unlock at `0x554E5D` and `0x555938`, the port turns each upright quad toward the game camera position before head tracking. Both eyes see the same geometry. To check this on a forest track, stop beside a tree, turn your head and lean sideways. The leaves should stay aligned with the branches as you look around. Driving past the tree still changes the angle of the sprites.

### Cockpit

The port samples the local driver's straight-ahead pose to locate the eyes relative to the seat. It keeps that offset fixed as the car moves, so the driver's steering animation cannot make the view sway. The `Cockpit eye from seat` log reports the offset in metres. The cockpit uses a 5 cm near plane for visibility tests to match the eye projection.

FlatOut 2 normally hides the driver, steering wheel and windows in the interior view. The Quest port temporarily shows the driver and wheel and shrinks the driver's head into the collar for the cockpit draw. It interpolates the four arm bones between adjacent frames of the game's steering animation. The original pose, visibility flags and camera are restored after drawing. Steering input, physics and game files are unchanged.

The cockpit steering wheel has 24 segments around the outside instead of 12. The renderer doubles the wheel's triangle count by splitting long rim edges and moving the new vertices onto the arc. It keeps the original spokes, hub and texture seams. Hooks at `0x5AD64E` and `0x5AD654` mark only the local wheel's indexed draw. The render thread reuses the refined mesh while its source vertices and indices stay the same.

Eye calibration and head scaling use the head centre from the skeleton's bind pose. After an ejection, the physics head can still hold its last position on the track. Using that position as the scaling pivot stretched the face across the cockpit when the driver returned to the seat.

The cockpit HUD uses [Saikava's race and derby layouts](https://github.com/Saikava/flatout2-vr/blob/3b609a6dc2e75ec16ca6849cc94929031ba074e2/src/render.cpp#L2707-L2757). The wheel hub sets the angles of the instruments relative to the seated eye. On first use, the port tests nine rays per instrument against the body mesh and brings the 73.2 cm radius closer if needed. The `Cockpit HUD` log reports the selected layout, radius and hub angles.

The player HUD pass runs from `0x477EDF` through the final sprite flush at `0x4793F0`. The renderer groups sprites by their screen bounds and handles the map mesh and later nitro and crash effects separately. A vertex shader projects the instruments directly into each eye with depth testing and no depth writes. Turn the wheel and lean sideways to check that the rim and hands can obscure the gauges. Try a derby to check the damage bars and contact timer. Check that looking back leaves the instruments in front of the car's seat, then switch to chase view to verify the floating HUD.

After `SetCarView`, the port clears the hidden bit on the local car's window batches in cockpit view. In the window pass, hooks at `0x5B115C` and `0x5B1161` mark each of those draws as intact or broken in the render queue. GLES draws the outward-facing layer from inside, tests depth against the cabin and skips depth writes so smoke and sparks remain visible through the glass.

Intact windows add only sun glints at 9% of their original strength. The render thread sets full transmission and disables Fresnel reflections so the glass leaves the scene colour and brightness unchanged outside the glints. It still mirrors the environment map vertically around eye height to sample the glints from its alpha channel. It restores the cached shader constants before the next draw. Broken windows keep the game's damage shader.

To check on Quest, compare the windscreen, side windows and rear window from the driver's seat before and after a crash. Check the view through cracks, a restart, the chase camera and a rival driving the same model. For a timing comparison, keep the track, resolution, refresh rate and head direction fixed and compare fresh images and repeats in `Pace stereo`.

In cockpit view, grass and other scenery are clipped across the whole car up to roof height. The footprint follows the lower collision box (`+0xE8`) with 18 cm extra at the front and 22 cm at the rear to cover the hood and trunk overhangs.

Light halos, smoke and sparks are clipped only inside the cabin so engine smoke stays visible above the hood. The cabin extends from the upper collision box (`+0x100`) down to the floor, with 17 cm for the doors and 40 cm at each end for sloping glass, capped at the lower body's edges. Both boxes include 12 cm above the roof.

Four pairs of hooks in the main view select the box for each pass. The vertex shader transforms each point from the tracked camera into box coordinates before applying either eye pose. The fragment shader discards only the part inside the box. This clipping excludes the car, driver, HUD and external cameras. To check it, drive through tall grass and a smoke cloud. Check that grass stays clear of the hood but remains visible beside the car. Lean towards a side window, look back and switch to a chase camera.

On the headset, press **X** to cycle through the five original views in order — two chase views, bumper, hood and cockpit. Switch views while turning, steer slowly through the centre and check both locks. Lean forward and look back to check for head geometry. After an ejection and reset, check that the hands are visible, the view is clear and the driver looks normal in chase view.

### Effects and textures

Stunt stadium spectators, fences and metal structures use one depth-writing pass with an alpha test. Pixels that pass are opaque. The cutouts in the metal remain open. The game normally blends a second copy over the scene. The Quest hooks in `0x557320` skip that copy for the selected stunt textures. Metal uses an alpha reference of 96 instead of 192 so the distant wire mesh and High Jump height markings remain visible. Spectators keep their original reference. The fire rings, road markings and other materials keep both passes.

Car resets, **Retry Race** fades and white flashes fill both eyes. The port marks each effect's draw batch on the render thread and maps its corners to the edges of each eye. The game controls colour, opacity and timing. The rest of the HUD stays at its usual depth. Look for `Full-eye viewport fade` under `FO2VR` the first time one of these effects runs in stereo.

FlatOut builds spark strips on the CPU. For this batch the port projects every point along the physical trail with the current tracked view. The game's normal camera history is untouched. The translator also preserves the forward copy that repeats the final vertex pair of short sparks. The log reports `Using tracked sky projection` and `Using tracked camera for spark trails` when the respective paths first run.

Fire and smoke use a separate batch of indexed quads. Each sprite faces the centre between the eyes and keeps the game's animated texture coordinates and colour. Its angular size is limited as the player passes through it. The `Tracked particle quads` log counts processed sprites and those limited near the viewer.

For the 22 light effects with `Oriented=0`, each halo faces the game camera position before head tracking. At `0x597D7E` the port replaces the local camera axes for one halo and removes the rotation caused by its position on screen. At `0x597F26` it restores the axes for the next visibility test. The game still controls size, brightness, blinking and timed rotation. The 22 directional effects, including headlights and guide arrows, skip both hooks. To check on Quest, stop near a streetlight and tilt your head. The glow should stay aligned with the lamp.

The sky faces, light halos, indexed particles and HUD share a dynamic vertex buffer. During stereo rendering the GLES backend submits their 24-byte vertices and 16-bit indices directly from the render thread's CPU copies. This keeps later updates to the same GPU buffer from changing queued draws. Static track geometry keeps its original GPU buffers. To check for intermittent corruption, compare consecutive frames while driving past the fire rings in High Jump and looking up towards the sunset in Farmlands 3.

The Quest renderer requests 8× anisotropic filtering for linearly filtered 2D textures with mipmaps, capped at the GPU's supported maximum. It leaves point-sampled textures, render targets and cube maps alone. The game controls source texture quality. The `FO2VR` log reports the selected level and reads back the first texture that uses it.

### Frame pacing

FlatOut advances physics in 10 ms steps. At 72 Hz, a car travelling at 30 m/s can move 30 cm in one frame and 60 cm in the next even when every refresh receives a new image. The Quest renderer uses the predicted OpenXR display interval to interpolate position and rotation between consecutive simulation samples. At that speed the target is about 42 cm per frame.

The port reads the game's list of updated scene nodes at `0x47374A` before the spatial index clears it. The car, attached parts and cockpit move together. Loose parts, track props, the ejected driver's 11 bones and the external camera use their own transforms at the same point in time.

The renderer uses temporary copies of rigid body matrices for track props and restores all transforms and pointers after drawing. Physics, steering and headset tracking keep their original timing. Interpolation targets a delay of 6 ms behind the latest simulation sample, capped at 15 ms. A camera cut or teleport skips the blend. After a repeated or skipped display prediction or more than two physics steps between samples, interpolation resumes after eight regular intervals.

OpenXR lends one acquired image to the render thread at a time. The image carries its own predicted eye poses and display time. GPU fences protect the image across the two EGL contexts. The render thread returns the image at Present and waits for the next one. There is no full-screen copy on the presentation path.

Stereo gameplay normally alternates between two scene swapchains. While the compositor uses one, GL can draw into the other. The chains switch roles only when GL returns a valid frame and OpenXR releases its image. This keeps the last frame available for repeats without queuing extra draws. Menus use a single chain.

Under heavy GPU load, alternating chains can make the intervals between new images less even. When the predicted display time jumps by more than 1.5 display periods, the renderer uses a single chain for the next eight regular intervals. This requires at least two images in that chain. Repeating a frame on schedule does not trigger the switch.

The `Scene swapchain images` log reports the image count in each chain. At 2064×2208 per eye, three extra stereo RGBA8 images take about 104 MiB before driver overhead or compression. If allocation fails, the game keeps using the first chain. On that path, if OpenXR returns the displayed image for drawing, the renderer reserves a different image before releasing the original unchanged. With only one image available, repeats are disabled during drawing.

During stereo gameplay at all refresh rates, the XR thread tries to lend the next image before submitting the current one. It only does this if a different image is available immediately. If a frame misses its submission, the XR thread repeats the previous image with its original pose and can collect the late frame after submission. It reserves that frame for the next refresh before letting GL start another draw. The recovery window ends half a display period after the XR thread wakes. Once both eyes are drawn, GL can discard depth and stencil. Only colour goes to OpenXR.

### Reading the logs

The optional upper-left FPS counter measures new game images per second on the OpenXR display timeline. A stereo pair counts once. The first measurement starts on entering a race or a menu. Frame timing and logging continue when the counter is hidden. In `FO2VR`, `Pace stereo` reports new frames, repeated submissions, timeouts, the per-eye size and the active refresh rate. `Stereo draws` counts draws that used multiview and draws that required two passes. Check `VrApi` separately for compositor stalls.

`Timing stereo` reports wall time on the render thread from taking an image to submitting the GL commands (`prepMs`), time waiting for an image (`glWaitMs`) and time a completed submission waited for collection (`readyMs`). GPU completion is asynchronous. `intervalMs` gives the shortest and longest intervals between new GL submissions. Timing restarts on the first fresh stereo image after a display mode change.

`early` counts submissions with the next image already lent out and `recovered` counts late images collected after a repeat. `maxPoseLateMs` measures the difference between the display time and the pose target, including repeats. `maxCullDeg` measures the largest angular difference between the culling and rendering poses. `over6deg` counts differences above the visibility margin.

### Frame traces

The debug APK keeps the last 21,600 stereo submissions in memory. When the XR session stops, the app replaces `files/vr-frames.csv` with that session's samples. Each row includes the display timestamp, game frame number, timings, physics tick count, game camera position, head centre relative to the seated origin in metres and left-eye orientation. Repeats keep the game frame number and have `new=0`. A missing tracked scene has zero game coordinates and tick count. The trace stays on the headset until retrieved or overwritten.

To check motion at steady speed, compare distances between consecutive fresh frames at equal display intervals. The `game_x/y/z` columns give the camera position before interpolation and `render_x/y/z` give the position used to draw the scene. Both exclude head tracking. The rendered distances should stay nearly constant when `physics_ticks` advances alternately by one and two. The `motion_lag_ms` column gives the interpolation delay applied to the camera. Check the cockpit and chase views, look back, reset the car and resume a paused race.

In stunt events, compare `new`, `early` and `recovered` during the countdown, approach and flight. Check a second throw and a crash with detached parts. Change the resolution while paused, resume, then suspend and resume the headset. Check the image counts and dimensions each time the chains are recreated.

At submission, `shown_texture` identifies the displayed image and `render_texture` identifies the image lent to GL. A zero means no image is out. The two nonzero IDs should always differ.

In `Timing stereo`, `noSky` counts fresh tracked frames with no sky draw calls. The CSV column `sky_draws` gives the number of sky draws per frame, counting a stereo pair once. These counters track submitted geometry. They cannot tell whether the GPU clipped it or how much of the sky was visible.

```sh
adb -s DEVICE_SERIAL pull /sdcard/Android/data/io.github.flatout2.quest/files/vr-frames.csv
```

### Automated races on Quest

The `raceTest` build installs **FlatOut 2 VR Race Test** as `io.github.flatout2.quest.racetest` with its own game files, saves, display settings and shader cache. Allow about 3 GB extra for the GOG files. The regular APK ignores test requests. Prepare the build inputs above and regenerate the translated code for the new hook before the first build.

```sh
work/venv/bin/python quest/tools/lift.py
(cd quest && ./gradlew :app:assembleRaceTest)
quest/tools/install.sh --race-test DEVICE_SERIAL work/gamedata
python3 quest/tools/race.py --serial DEVICE_SERIAL --off-head --output work/races/before
```

Leave the headset on a stable surface. During automation the view stays straight ahead in the cockpit regardless of headset orientation. OpenXR still supplies both eye projections and the IPD. `--off-head` temporarily simulates a worn headset on supported Quest firmware. The runner restores the proximity sensor on exit if it enabled the override. If the host disconnects during automation, send `adb -s DEVICE_SERIAL shell am broadcast -a com.oculus.vrpowermanager.prox_far` followed by `adb -s DEVICE_SERIAL shell am broadcast -a com.oculus.vrpowermanager.automation_disable` and check `adb -s DEVICE_SERIAL shell dumpsys vrpowermanager` for `Virtual proximity state: DISABLED`.

The default suite runs Midwest Ranch 1, Timberlands 1 and City Central 1 for 105 seconds each. Use `--tracks 28 1 10 --repeat 2 --seconds 105` for two passes. The duration range is 10–175 seconds so a complete drive fits in the trace buffer even at 120 Hz. The regular circuit IDs come from `Levels.bed`.

| IDs | Courses |
|---|---|
| 1–3, 4–6 | Timberlands, Pinegrove |
| 10–12, 13–15, 16–18 | City Central, Downtown, Water Canal |
| 22, 23, 24 | Desert Oil Field, Desert Scrap Yard, Desert Town |
| 28–30, 31–33 | Midwest Ranch, Farmlands |
| 40–42, 43–45 | Riverbay Circuit, Motor Raceway |

Each process consumes one `race-test.request`. The game starts a four-lap single race with car 12, skin 1 and seven opponents. The local driver uses the game's rival AI with profile 1. Recording starts at the first fresh stereo frame after the countdown and ends on a fresh frame. The app saves the CSV and exits. The runner checks the run ID, track, duration, display mode, field size, starting camera and movement. Loss of focus during measurement invalidates the run. Traffic, collisions, starting positions, shader cache contents and thermal conditions can vary. Compare repeated passes at the same resolution and refresh rate, using the same parts of the course.

The output directory contains a suite `summary.json`. Each race has its request, `run.json`, `logcat.txt`, `vr-frames.csv`, `windows.csv` and its own `summary.json`. The summary ranks the ten one-second windows with the most missed refreshes. A miss is a repeated image or a refresh skipped between consecutive predicted display times. Frame time percentiles use intervals between fresh images. Each window includes the frame and car position at the longest interval and peak values for render preparation, draw count, two-pass draws, shader program setup, texture creation and upload, game file access and synchronization. These timings can overlap. They measure work on CPU threads. Where available, VrApi samples from the same process give approximate GPU load, clocks and app time for the surrounding second.

Open `route.svg` in a browser to locate stalls on the driven path. Hover over an orange marker for the time, frame number, interval, missed refreshes and car position. Each marker identifies the first new image after the delay.

Use a new output directory for each comparison. Add `--max-miss-pct 1` to return a failure if any run exceeds 1% missed refreshes.

The regular Quest APK and the race runner precompute D3D9 alpha comparison thresholds when render state changes. This is the default `--alpha-range` mode. To benchmark the original shader, repeat the same route with `--no-alpha-range` in Race Test. Check the `alpha_range` field in the trace (1 for precomputed thresholds, 0 for the original shader). Warm up both shader variants first. Check `layers`, GPU clocks and route positions before comparing. A Guardian prompt or a system panel can add compositor work. If Guardian requires attention, check the play area on the headset before retrying.

Offline analysis also accepts regular debug traces and excludes gaps in the game frame sequence, such as time spent in menus.

```sh
python3 quest/tools/race.py --analyze work/races/before --output work/races/review
python3 quest/tools/race.py --analyze vr-frames.csv
```

### Running the native checks

Run `quest/tests/run.sh` after preparation with a C++17 compiler, Mesa, EGL and GLES development headers installed. The Touch test checks the default look-back binding and the repair of older control maps. On load, the port moves the left grip from unused action 2 to Reverse Camera (action 4) only if both entries still match the old defaults. Custom bindings stay in place.

The motion test checks travel and rotation at 72–120 Hz, missed refreshes, camera cuts and teleports. The cockpit test uses simulated guest memory to check seat calibration, arm animation, ejection, detached parts and restoration after drawing.

The renderer tests check projection math, tracked camera rotation and restoration, anisotropic filtering and sampler reset, shader translation, FPS accounting and shared image ownership. They also render a test shape through the shader on a headless GLES context. Check the headset separately with `adb -s DEVICE_SERIAL logcat -s FO2VR`. The log distinguishes OpenXR initialization, tracking, guest frames and transitions into stereo.

### Early performance measurements

Before enabling anisotropic filtering, direct rendering and multiview, three eight-car career runs on Quest 3 with GOG build 26697 produced the following measurements near the start of the race. Results vary by track and workload.

| Per eye | Game frames/s | Distinct stereo pairs/s picked up by the XR thread |
|---|---:|---:|
| 1280 × 960 | 72.0 | 68.9 over 55 s |
| 1600 × 1200 | 72.0 | 65.5 over 60 s |
| 1920 × 1440 | 72.0 | 66.1 over 65 s |

These counters measure different stages. Use `NFSU2` log lines containing `Guest D3D9 frame=` for the game and `FO2VR` lines containing `Guest frame` for the XR thread.

### Capturing a frame

In a debug build, create `capture.request` inside the app's external `files` directory to capture the next sampled game frame. The app writes `capture.rgba` in top-to-bottom RGBA8 order, one eye wide in menus or two eyes wide in a race, at the selected resolution. The capture excludes the separate FPS layer and system UI.
