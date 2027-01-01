# PMR VR Fix

Unofficial fix for the VR problems in **Project Motor Racing**: wrong colours, broken DLSS, stutters, freezes, seating height and more. It also adds a settings panel in the headset.

![All pages of the settings panel](docs/overview.png)

> [!IMPORTANT]
> - **Offline only.** The fix replaces a file of the game and changes the running game in memory, which the anti-cheat could object to. Run `uninstall_vrpatch.bat` before you race online.
> - Made for game version **2.4.0.1** (Steam). With another version some or all parts may stay off.
> - Not affiliated with the developers or publisher of the game. Use at your own risk.

## Download

Ready-made files, the same package in both places:

- [Latest release on GitHub](https://github.com/MJFox78/pmr-vr-fix/releases/latest) (take `PMR_VR_Fix_….zip`, not "Source code")
- [PMR VR Fix on Overtake](https://www.overtake.gg/downloads/pmr-vr-fix.90287/)

1. Close the game.
2. Extract all files into the `x64` folder of the game.
3. Run `install_vrpatch.bat`.

An update works the same way and keeps your settings in `pmr_vr_fix.ini`.

Press **Ctrl+Enter** while driving to open the settings panel. DLSS is not switched on by the installer, you do that in the panel. All settings are explained in [README_vrpatch.txt](package/README_vrpatch.txt).

## Features

**Fixes**
- Colours in the headset
- DLSS in VR, with its own history for each eye
- Stutters, freezes and the 60 fps limit in the menu
- Seating height, centring and recentring
- Hard edge in the light of the headlights
- Mouse position and squeezed menu on wide monitors

**Optional**
- Quad views by Sele81: very sharp where you look, few pixels around it. Also for SteamVR, as one picture per eye
- Foveated rendering with eye tracking
- DLSS mode and model, sharpness, texture detail, picture controls
- Light adaptation and depth of field that follow your eyes
- Virtual mirror: a wide mirror that floats in the car, wherever you want it
- Mirrors: turn each one, saved per car, or switch them all on or off
- Fewer opponents: draw only the nearest ones, separately for your view and the mirrors
- Horizon lock: the world stays level when the car brakes, accelerates or jumps over kerbs, adjustable from 0 to 100 %
- Small display with frames per second and the load of CPU and GPU
- Picture on the monitor for streams and videos: without black bars, calm when you move your head, or joined from both eyes and wider
- Seat position

DLSS and everything based on it needs an NVIDIA RTX card.

![Picture in the virtual mirror](docs/virtual_mirror.png)

## Credits

All credit for the quad views goes to **Sele81**. They come from his mod [PMR Quad Views](https://github.com/Sele81/pmr-quad-views) and were adapted for this fix, see the folder [src/qv](src/qv) and [LICENSE_quadviews.txt](LICENSE_quadviews.txt). Thank you! Please report problems with the built-in version here and not to him.

## How it works

The fix is installed as `openxr_loader.dll` and passes all calls on to the original file, which is kept as `openxr_loader_orig.dll`. Game code is only changed in memory, never on disk. Every place is found or checked by its byte pattern first. If it does not match, that part stays off.

| Path | Content |
|---|---|
| `src/pmr_vr_fix.c` | the fix and the settings panel |
| `src/vm_code.h` | virtual mirror |
| `src/car_code.h` | limit for the number of opponents |
| `src/hud_code.h` | FPS, CPU and GPU display |
| `src/hz_code.h` | horizon lock |
| `src/mon_code.h` | picture on the monitor |
| `src/flat_code.h` | quad views as one picture per eye, for SteamVR |
| `src/qv` | quad views by Sele81, adapted |
| `package` | installer, settings file and manual |

## Build

Needs Python and Zig 0.17:

```
pip install ziglang
build.bat
```

The result is in the folder `dist`.

## Reporting problems

Please open an issue with your headset, your graphics card and the file `pmr_vr_fix.log` from the `x64` folder. Copy the log before you start the game again, because every start overwrites it.

## License

[MIT](LICENSE), quad views: [MIT](LICENSE_quadviews.txt)
