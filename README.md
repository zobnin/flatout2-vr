# FlatOut 2 VR

An unofficial, standalone VR port of **FlatOut 2** for **Meta Quest 2 and Quest 3**. The game runs on the headset. Once installed, you can play without a PC or a streaming connection.

Switch to the driver’s seat with **X**, look through the side window as a rival pulls alongside, or turn around to watch the pileup behind you. The original game handles the racing, damage and physics. The Quest port adds stereoscopic rendering, head tracking and Touch controls.

[Installation](#install-on-quest) · [Controls](#touch-controls) · [VR settings](#vr-display-settings) · [Developer guide](quest/README.md) · [Credits](#credits) · [Support me on Patreon](https://www.patreon.com/cw/zobnin)

## Project status

The port is experimental. Testing on Quest 3 has covered career races, single races and stunt events. Performance varies with the track, the number of cars and the selected resolution.

- Races run in stereo with head tracking in both cockpit and external views. Menus appear on a virtual screen.
- In the cockpit, the driver's hands follow the steering wheel as you steer with the left stick. The view uses the driver's seating position in each car. The clear windows catch glints of sunlight and show cracks after impacts.
- The triggers give you independent analog throttle and brake control. You can remap driving actions in the game.
- You can adjust resolution, refresh rate, the FPS counter and the race HUD from the pause menu. Up to 8× anisotropic filtering keeps road textures clearer in the distance.
- The original PC game hides the wheels on distant cars while their bodies are still visible. The Quest port keeps the wheels visible without increasing the overall draw distance.
- Tree canopies and the glow around streetlights stay in place when you turn your head or lean to look out of the car.
- The headset installer reads Steam and GOG files directly from local storage and checks them before installation.

## Install on Quest

You need two Touch controllers and your own [supported PC copy of FlatOut 2](#supported-game-files) from Steam or GOG. The APK includes the ARM64 runtime and recompiled code. You supply the original game files during setup.

1. **[Download the latest APK](https://github.com/zobnin/flatout2-vr/releases/latest)** and sideload it on your Quest. Each release includes a SHA-256 checksum. To build from source, follow the [Linux build guide](quest/README.md#build-on-linux).
2. **Copy the game to the headset.** Put one of the sources below in **Downloads**. Leave about **3.6 GB free** in addition to the source files.
3. **Open FlatOut 2 VR.** Select **Choose folder** and open the folder containing `FlatOut2.exe`, then select **Use this folder**. For a ZIP or GOG installer, select **Choose BIN or ZIP** and pick the file.
4. **Select Play in VR** once verification finishes. You can now delete the source copy from Downloads. Keep your original PC files.

### Supported game files

| Edition | What to copy to Quest |
|---|---|
| Steam · build `26563770` | The `steamapps/common/FlatOut 2` folder or a ZIP of it. The installer needs only `FlatOut2.exe`, `d3dx9_30.dll`, `filesystem`, `data.bfs` and `zoom_platform.bfs`. |
| GOG · offline installer `1.0 (26697)` | Just `setup_flatout_2_1.0_(26697)-1.bin`. Quest extracts the game and the DirectX DLL from this file. The setup EXE can stay on your PC. |
| GOG · installed game | A folder or ZIP containing `FlatOut2.exe`, `d3dx9_30.dll`, `filesystem`, `fo2a.bfs`, `fo2b.bfs` and `fo2c.bfs`. Include `patch` and `patch1.bfs` together if present. The installer can also extract the DLL from `__redist/DirectX/Apr2006_d3dx9_30_x86.cab`. |

Use unmodified files from one edition. ZIPs must contain a single game folder and have no password. If verification fails, check the filenames in the error message against the table above.

### Updates and saves

Release builds check GitHub for updates at startup. Choose **Download and install** and confirm on your headset. If prompted, allow FlatOut 2 VR to install apps. Choose **Later** to play now, or **Skip this version** to wait for the next release. You can still play offline. The check waits up to 2.5 seconds, and **Continue** skips it immediately.

If you have v0.1.0 or the headset blocks installation, [download the latest APK](https://github.com/zobnin/flatout2-vr/releases/latest) and install it over the existing release. Updating in place keeps your game files, career and VR settings.

Locally built debug APKs use a different signing key and skip the update check. Android may require you to uninstall the debug build before switching to a release. **Back up your career before uninstalling.** The headset stores profiles in `Android/data/io.github.flatout2.quest/files/gamedata/Savegame/` and VR settings in `Android/data/io.github.flatout2.quest/files/vr-display.cfg`.

To switch editions or reinstall, close the game and copy the new folder, ZIP or BIN into `Android/media/io.github.flatout2.quest/Import/`. Open FlatOut 2 VR, select the source and confirm the replacement. This folder also works if the system file picker is unavailable. Empty it after import to go straight into VR on subsequent launches.

The installer verifies the new files before replacing the old ones. Cancelling a copy leaves the previous installation intact. Your Quest career and display settings stay in place. PC saves are skipped.

## Multiplayer

Online play uses [RenwSpy](https://github.com/dead-game-entrepreneurs/renwspy), a community service. Open **Multiplayer → Online (PC)** on both headsets. One player selects **Create Game** and chooses a track. The other selects **Find Games**. Other players can see your profile name.

**Online (Zoom Platform)** has a separate list of rooms. Both Quest editions can use either list. PC players also need to use RenwSpy and the same list to find your room. **LAN** remains available on the same local network without RenwSpy.

Online play is experimental. A Quest 3 and a PC on the same local network each hosted a room through **Online (PC)**. Both players finished a race and returned to the lobby. Play across separate networks is still untested. See [multiplayer settings](quest/README.md#multiplayer) to change servers or disable online play.

## Touch controls

Use the **left stick** to navigate menus, **A** to confirm and **B** to go back. **X** activates the extra action shown on screen, such as viewing high scores or opening the profile deletion dialog. Menu prompts switch to keyboard icons when you use a paired keyboard.

Click the left stick to open the on-screen keyboard when creating a profile. Use **A** to type, **X** to erase, **Y** for Shift and **B** to close it.

| During a race | Touch control |
|---|---|
| Steer | Left stick |
| Accelerate | Right trigger |
| Brake or reverse | Left trigger |
| Handbrake | B |
| Nitro or launch the driver in stunts | Right grip (RG) |
| Look back | Hold the left grip |
| Change camera | X |
| Reset car | Y |
| Shift up or down in manual mode | Right stick up or down |
| Show player list | Click right stick |
| Pause | Menu button on the left controller |

In stunts, hold **RG** to raise the launch angle and release it to launch the driver. Squeeze it again for a nudge in flight or to bounce off the water in **Stone Skipping**.

To remap an action, open **Options → Configure Controls**. Select the action with **A**, release the controls, then press the new button or move the stick or trigger. The left menu button cancels the assignment.

For a short vibration in both Touch controllers when your car takes a hit, open **Options → Controller Options** and turn **Force Feedback** on. Adjust **Force Level** to set the strength. FlatOut 2 determines how hard the impact was. Normal steering and driving over rough ground produce no continuous vibration.

## VR display settings

Open **Options → Game Options** from the main menu or **VR Display** from the pause menu. Both screens control the same settings. Move the left stick up or down to select a row and left or right to change it. Press **B** to save and return.

In the cockpit, the speedometer and nitro gauge sit on the dashboard behind the steering wheel. Your position is on the left. The lap counter, map and rival information are on the right. The instruments stay in the car when you turn your head. Other views keep the floating HUD.

Set **Race HUD** to **Off** to hide the gauges, map and position in any camera view, even on the starting grid. The countdown, pause menu and results stay visible. The setting carries over to the next session. **FPS Counter** works independently.

**Cockpit Glass** shows sun glints and crash damage on the windows. Intact glass leaves the view from the driver's seat clear and untinted. Turn it off to hide the glass. Other cameras and rival cars keep their usual windows.

| Headset | Default resolution per eye | Refresh rate | FPS counter | Race HUD | Cockpit Glass |
|---|---:|---:|---|---|---|
| Quest 2 | 1832 × 1920 | 72 Hz | Off | On | On |
| Quest 3 | 2064 × 2208 | 72 Hz | Off | On | On |

Start at **72 Hz**. The refresh rate sets the display target. The optional FPS counter shows how many new frames the game actually renders each second. If a busy race feels uneven, lower the resolution one step and check the counter again. **Reset to Defaults** restores the settings above along with the game's other defaults.

## Known limitations

- The port skips video playback.
- Higher refresh rates can introduce judder or visual artifacts. If this happens at 90 or 120 Hz, switch back to 72 Hz.

For build instructions, renderer details, frame timing and diagnostic captures, see the [Quest developer guide](quest/README.md).

## Credits

**Bugbear Entertainment** created FlatOut 2, and **Empire Interactive** published it. Thanks to the original team for the handling, destructible tracks and spectacular crashes that make this game worth revisiting in VR.

Special thanks to **[badcats72](https://github.com/badcats72)**, author of [FlatOut 2 for PortMaster](https://github.com/badcats72/flatout2-portmaster). Their work recompiling the PC game for ARM64 and translating Direct3D 9 to OpenGL ES made this standalone Quest port possible. The [original PortMaster README](https://github.com/badcats72/flatout2-portmaster/blob/a806cde5e42762fd3c9b836b2b988521303c7c2d/README.md) covers the Linux handheld version.

Thanks to **[Ivan Filatov (Saikava)](https://github.com/Saikava/flatout2-vr)** for the PC VR mod's cockpit research, eye placement, dashboard layout, steering animation smoothing and window rendering.

The port also builds on the [NFSU2 recompilation runtime](https://github.com/manuelpllull/nfsu2-recompiled-r36s), [pcrecomp](https://github.com/sp00nznet/pcrecomp), MojoShader and OpenXR.

## License

The port’s source code is available under the [MIT license](LICENSE). See the [third-party notices](THIRD_PARTY_NOTICES.md) for dependency licenses. FlatOut 2 and its assets belong to their respective rights holders. This is an independent fan project.
