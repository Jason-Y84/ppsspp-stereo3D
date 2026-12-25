# PPSSPP Stereo 3D

A stereo 3D build of [PPSSPP](https://github.com/hrydgard/PPSSPP), based on upstream 2.0.2.

It gives PSP games a real two-eye stereo picture on 3D displays, AR glasses, VR headsets and ordinary
screens. Apart from the stereo work, this is the same emulator as upstream.

## Features

**The two eyes are drawn together**

Both eyes are rendered in the same frame rather than drawing the picture twice, so turning stereo on
costs GPU bandwidth instead of double the work. At PSP resolution most devices keep their frame rate.

**Four display modes**

Side by side (half width), side by side (full width), top and bottom, and red/blue. The red/blue mode
works on any screen with a pair of anaglyph glasses.

**Adjustable separation and convergence**

Separation sets how deep the picture looks: the larger it is, the stronger the parallax between near
and far objects, and too much of it gives a double image and tired eyes. Convergence sets how far the
picture pops out of the screen: raise it and more of the scene floats in front of the screen, lower it
and the picture sinks behind the glass. Separation is a fraction of the screen width, so the same
value behaves the same in every game.

**Stereo UI**

Menus, messages and touch buttons are drawn once per eye as well, so you can open the settings and
tune the picture without taking the glasses or headset off.

**Per-game settings**

Every game stores its own stereo switch and values. Changes made in the main menu become the defaults
for new games; changes made in a game affect only that game.

**AR glasses (Android)**

Xreal, RayNeo and similar glasses mirror the phone screen by default, so what you see in them is the
same picture shrunk down in front of your eyes. PPSSPP can send the game straight to the glasses'
own screen instead (Graphics settings, **External display → Show the game**) and fill it side by side,
half width per eye. The glasses do the stereo combining, so the picture fills the view.

**Cardboard VR (Android)**

Upstream already has Google Cardboard support, which splits the screen into one lens view per eye,
but both views hold the same picture, so the game stays flat inside the holder. This fork connects
the stereo path to it: turn on **Stereo rendering** and each lens view gets that eye's own picture, so
the game finally has real depth in the cardboard. Turn the mode on with **Enable Cardboard VR** in the
display layout settings, then size each lens view and shift it with the screen size and X/Y shift
settings to match your holder.

**Shader Hunt**

Some games draw interface elements (health bars, subtitles) with the same perspective matrix as the
scene, so with stereo on they pick up parallax and look like they float inside it. Other games draw
things that belong in the scene (lights, decals, particles) with an orthographic matrix, which leaves
them flat on the screen. Shader Hunt adjusts either case while the game runs, draw by draw: it can
flatten what should stay on the screen, pull what belongs in the scene back into stereo, and make a
crosshair or a name tag follow the depth of the surface behind it. Rules are stored per game in plain
files, so they can be copied to another device or shared.

## Supported devices

The stereo settings only appear when the current backend supports multiview rendering. Otherwise the
emulator runs as a flat screen.

| Platform | Backend | Stereo | Notes |
|---|---|---|---|
| Windows (x64 / Win32) | Vulkan | Yes | Recommended |
| Windows | OpenGL | Driver dependent | Needs `GL_OVR_multiview` from the driver |
| Windows | Direct3D 11 | No | Use Vulkan or OpenGL instead |
| Android | Vulkan | Yes | Recommended |
| Android | OpenGL ES | Driver dependent | Needs GLES 3 and `GL_OVR_multiview2` |
| iOS / iPadOS | Metal | Yes | A12 and newer (iPhone XS / iPad 8th generation onwards) |
| Quest and similar | OpenXR build | Yes | The headset build uses VR stereo, see below |

The Metal and MoltenVK backends on macOS carry the same stereo code, but this fork only builds the
iOS version and ships no macOS build. Build one yourself if you need it.

## Using it

### 1. Turn stereo on

Settings → Graphics → **Stereoscopic 3D** → **Stereo rendering**.

If the section is missing, the current backend cannot do it: on Windows switch the backend from
Direct3D 11 to Vulkan or OpenGL (OpenGL needs driver support for `GL_OVR_multiview`); on Android try
Vulkan or OpenGL ES and update the GPU driver if neither works; on iOS you need an A12 or newer
device.

### 2. Pick a display mode

In the same section, open **Stereo display mode**:

| Mode | Suits |
|---|---|
| `SideBySide` | Side-by-side 3D displays and AR glasses (default) |
| `SideBySideFull` | Glasses that split the picture down the middle and stretch each half to an eye |
| `TopAndBottom` | Top-and-bottom 3D displays and TVs |
| `RedBlue` | Any screen with a pair of red/blue glasses |

### 3. Tune separation and convergence

| Setting | Default | Range | Effect |
|---|---|---|---|
| Stereo separation | 0.02 | 0 – 0.1 | How deep the picture looks; 0.02 is about 2% of the screen width |
| Stereo convergence | 4.0 | 0.1 – 5000 | How far the picture pops out of the screen; higher floats more of it in front |

Set separation first until the depth is obvious without a double image, then use convergence to
decide how far the whole picture comes out of the screen. Both take effect immediately, no restart.

A gamepad works as well as the touch screen: with a pad connected on Android or iOS, put the focus on
a slider and use left/right on the d-pad. The headset build also accepts the trigger for dragging the
slider, so you can tune it with the headset on.

### 4. Changing settings with the glasses on

Tick **Stereo UI (one copy per eye)** and menus, messages and touch buttons are drawn once per eye,
giving an interface that merges normally in the glasses or headset. This switch is global and can be
turned on from the main menu.

### 5. The eyes are the wrong way round

Tick **Stereo swap eyes**. Some 3D displays and glasses swap left and right; this is a per-game
setting.

### 6. Per-game storage

Separation, convergence, the eye swap and the stereo switch are all per game. The first time you
change one while playing, the game gets a config file of its own and later changes go only there,
leaving other games alone. To put a game back on the global defaults, use **Delete game config** in
the pause menu.

## Tips

- Start from the default separation of 0.02. Lower it if you see a double image or your eyes get
  tired, raise it if the picture looks shallow.
- Convergence sets how far objects pop out of the screen. Raise it to float more of the scene in
  front, lower it to push the whole picture behind the screen.
- If the frame rate drops with stereo on, lower the internal resolution first. Stereo does not change
  the rendering resolution; it stores the colour and depth of each frame twice.

## AR glasses (Android)

1. Plug the glasses in
2. Graphics settings → **External display** → **Show the game**
3. Use **Choose the display** to name the screen directly. AR glasses are often treated as generic
   peripherals, so automatic selection skips them
4. Tick **Stereo UI** so the menus are split per eye in the glasses too

The output is laid out side by side across the full width, half of it per eye, and the glasses
stretch each half back to normal proportions for a full stereo picture. Note that **Play on this
screen** switches the output back to mirroring, after which the glasses show a shrunken copy; run
step 2 again to get the full picture back.

## VR headsets (OpenXR)

The headset build (`ppsspp-stereo3D-openxr-<version>.apk`) puts the game picture on a virtual big
screen. Its three settings live in the VR settings group and are stored per game:

| Setting | Default | Range | Effect |
|---|---|---|---|
| Big screen size | 100% | 30 – 300% | How large the screen looks |
| Big screen distance | 4.0 m | 0.5 – 10 m | How far the screen is from your eyes |
| Big screen curvature | 100% | 0 – 100% | 0 is a flat screen, 100 is a curved one |

Bringing the screen closer and making it larger fills your view and makes it more immersive;
curvature bends the sides towards you so the picture does not leave your view when you look towards
an edge. All three take effect immediately.

## Shader Hunt

Some games draw interface elements (health bars, subtitles, name tags) with the same perspective
matrix as the scene, so with stereo on they pick up parallax and seem to float inside it; those need
to be pushed back to screen depth. Other games draw things that belong in the scene (lights, decals,
particles) with an orthographic matrix, which leaves them flat on the screen; those need to be pulled
back into stereo. Shader Hunt handles both, and a change applies to the next draw without restarting
the game.

With the switch on, a readout above the picture names the selected shader. The keys:

| Key | Action |
|---|---|
| `0` | Show / hide the readout |
| `1` / `2` | Previous / next shader (previous / next draw while walking) |
| `3` | Write the selected shader's details to a file |
| `4` | Switch between vertex and pixel shaders |
| `5` | Make this draw follow the depth of the surface it covers, which suits crosshairs and name tags |
| `6` | Put the selected pixel shader (or the current draw while walking) into stereo |
| `7` | Always keep the selected vertex shader in stereo |
| `8` | Flatten one draw in the walk, holding it at screen depth |
| `9` | Walk the draws of the selected pixel shader, stepping through them with `1` / `2` |

Rules are stored per game under the PSP folder (the memory stick directory, the one holding
`SAVEDATA`, `SYSTEM` and `GAME`):

```
PSP/hunt/<game ID>/
```

`<game ID>` is the same folder name as in `PSP/SAVEDATA/`, for example `PSP/hunt/ULUS10041/`. Where
the PSP folder lives by default:

| Platform | Location |
|---|---|
| Windows | `Documents\PPSSPP\PSP` (`memstick\PSP` beside the exe for a portable copy) |
| Android | `PSP` in the root of internal storage, or `Android/data/org.ppsspp.ppsspp/files/PSP` when access is restricted |
| iOS | Files app → PPSSPP → `PSP` |

The folder is created the first time a rule key is pressed. If you changed the memory stick
directory in the settings, that one is used instead. A rule takes effect the next time the game
starts; the whole `hunt` folder can be copied to another device and a wrong rule is undone by
deleting its file.

The keys work on the Windows build for now. Phones and headsets have no number keys, so a rule
cannot be recorded on the device itself; rule files can be copied over from Windows instead.

## Downloads and builds

Builds are named after the upstream version plus the `stereo3D` marker:

| Build | File name | Folder |
|---|---|---|
| Android | `ppsspp-stereo3D-android-<version>.apk` | `releases/android/` |
| Android, headsets (OpenXR) | `ppsspp-stereo3D-openxr-<version>.apk` | `releases/vr/` |
| Windows (x64 + Win32 + assets) | `ppsspp-stereo3D-windows-<version>.zip` | `releases/windows/` |
| iOS (unsigned, sign it yourself) | `ppsspp-stereo3D-ios-<version>.ipa` | `releases/ios/` |

Building it yourself:

- Windows: `Windows/PPSSPP.sln` with MSBuild, target `PPSSPPWindows`, once for `x64` and once for
  `Win32`
- Android: `gradle :android:assembleNormalDebug` (`:android:assembleVrDebug` for the headset build),
  with `-PANDROID_VERSION_CODE` / `-PANDROID_VERSION_NAME`
- iOS: CI only (`.github/workflows/manual_generate_ipa.yml`); a local build needs signing set up

The full commands, dependencies and output locations are in [AGENTS.md](AGENTS.md) and
[docs/building.md](docs/building.md).

## Known limitations

- **No stereo on Direct3D 11**: use Vulkan or OpenGL.
- **Post-processing filters**: with side-by-side or top-and-bottom output the user's post-processing
  chain runs once per eye; filters that combine both eyes in one draw (red/blue and the like) and
  filters that depend on the previous frame are skipped.
- **Frame drops on AR glasses**: on some Android devices the glasses' own output drops frames; the
  cause is not found yet.
- **Shader Hunt is Windows only for now**: phones and headsets cannot record rules on the device
  itself, but rule files can be copied over from Windows.
- **Older devices**: stereo stores the colour and depth of each frame twice, so devices short on
  memory bandwidth can drop frames; lower the internal resolution first.
- **Save states**: only settings were added, save states are unaffected.

## Credits and license

- The emulator is [PPSSPP](https://github.com/hrydgard/PPSSPP) by Henrik Rydgård and contributors.
  Upstream's full release notes are in the
  [upstream README](https://github.com/hrydgard/PPSSPP/blob/master/README.md).

Licensed under the same terms as upstream: GPL 2.0 or later.
