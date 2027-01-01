PMR VR FIX 1.8 by MJFox
With quad views by Sele81 (https://github.com/Sele81/pmr-quad-views)
Unofficial VR fixes for Project Motor Racing (PC, Steam)
========================================================

WHAT IT FIXES
- Colours: the image in the headset was too dark with too much contrast.
- DLSS in VR: the game locks DLSS in VR, and forcing it on in the settings files
  gives a pixelated image that shimmers. With this fix DLSS works properly, and
  you can switch it on in the settings panel (see below):
  * each eye gets its own DLSS history
  * the motion vectors have the correct size, so asphalt and trees no longer
    shimmer when you move your head
- Mouse: on monitors wider than 16:9 the mouse did not match the buttons on the
  monitor while VR was running.
- Menu on the monitor: on monitors wider than 16:9 the menu was squeezed while VR
  was running. Now it has the right proportions.
- Frame rate in the menu: the game limits itself to 60 fps there, too slow for
  every headset. In VR the headset now sets the pace.
- Seating height: the game's own recentring ignored the height, so you could
  sit far too high or too low in the car. Now it resets the height as well.
- Centring the view: if your head was turned more than 90 degrees away from the
  zero direction of the headset, the game centred the view at a wrong place.
  Now it works in every direction.
- Recentring with the button of the headset: the game ignored it and you ended up
  in the wrong place. If your headset reports it to the game, the view is now
  centred again as soon as you hold your head still for a moment.
- Hard edge in the light of lamps: at night the light of the headlights ended at
  a hard, stepped edge, on the left in the right eye and on the right in the left
  eye. The game sorted the lamps for one shared view between the eyes. Now each
  eye gets its own.
- View after the start: the menu could be anywhere around you. The view is now
  centred once, as soon as you wear the headset and hold your head still for
  about 1.5 seconds. Look straight ahead at that moment.
- Freezes: the picture could freeze for 2-3 seconds while driving, because the
  game rewrites its shader archive (about 1 GB). In VR this now waits until
  you are in a menu or quit the game.
- Small stutters with fast wheels and pedals: devices with 1000 or more reports
  per second flood the game with input messages. Fetching them could cost
  10-30 ms in a single frame. The time per frame is now limited and the rest is
  fetched in the next frames. No input is lost.
- Stutter at the start of a drive: as soon as the game needed one more memory
  block for its render targets, it threw all of them away and built them again,
  about 100 ms each time, sometimes every other frame for seconds. A few new
  blocks are now simply added. A short stutter right after loading remains.
- Wasted work: the game threw away the shadow object of the second eye in every
  frame and built it again, which cost almost 1 ms of processor time.
- Optional: quad views by Sele81, very sharp where you look and few pixels around it
- The mirrors of your car can be adjusted and switched on or off while driving
- Optional: a virtual mirror, wide and wherever you want it
- Optional: draw only the nearest opponents, in view and in the mirrors
- Optional: horizon lock, the world stays level when the car brakes or jumps over kerbs
- Optional: a small display with fps and the load of processor and graphics card
- Optional: the picture on the monitor fills the window and stays calm when you move
  your head, for streams and videos
- Optional: light adaptation and depth of field that follow your eyes
- Optional: sharpening, finer textures, brightness, contrast, saturation and
  foveated rendering with eye tracking (see below).

SETTINGS PANEL IN THE HEADSET
Press Ctrl+Enter while you are driving. Ctrl+up/down selects a line,
Ctrl+left/right changes it, Ctrl+page up/down shows another page, Ctrl+Enter
closes the panel. Changes are visible at once and are saved. While you change
something the panel becomes almost transparent, so you can see the effect.
The game window must be active.
If Ctrl+Enter does not suit you, set another key with PanelKey in pmr_vr_fix.ini,
e.g. PanelKey=F9 for Ctrl+F9.
Page "Foveated"
- Method: off, foveated rendering or quad views. Only one of them at a time.
  Below are the settings of the chosen one, and at the bottom of the panel a short
  explanation of the selected line.
Page "Picture"
- DLSS: off, Performance, Balanced, Quality, Ultra Quality or DLAA
- DLSS model: F, J or K. Try which one looks best to you. The time next to it is
  what DLSS costs for both eyes per frame.
- Sharpness: 0 to 100 %. While this line is selected, the left part of the picture
  is shown without and the right part with sharpening.
- Texture detail: finer textures with DLSS
- Brightness, contrast and colour saturation
Page "Eyes"
- Eye tracking on or off. Off: everything uses the centre of the view.
- Light adaptation and depth of field (see below)
Page "Mirrors"
- Rear-view mirrors: on, off, or as in the game, where they depend on the graphics
  settings. Every mirror is a picture of its own, so "off" saves time.
- Two lines for each mirror of your car: up or down, left or right. They are saved
  per car. A mirror appears after you have looked at it once in this car. Screens
  that replace a mirror cannot be adjusted.
Page "Virtual mirror"
- A wide mirror that floats in the car, off by default. You can set its width, its
  place in the car, the angle of view and where its camera looks.
- "Camera behind the driver": move it back if you see parts of your own car.
Page "Cars"
- How many opponents are drawn, separately for your view and for the mirrors: all,
  or the nearest 1 to 20. The panel shows how many are drawn at the moment.
Page "FPS"
- FPS, CPU and GPU display: off, follows the head or fixed in the car. Below you
  set its place and size.
Page "Monitor"
- Picture on the monitor: whole picture or fills the window, and which part of the
  picture is visible then
- Monitor: joined from both eyes, on (wider) or off (left eye only)
- Monitor: seam fits at a distance of: automatic, or a fixed distance
- Monitor: calm picture: off, a little, medium or strong
- Monitor: sharp part of quad views, shown or not shown
Page "General"
- Centre the view now (Ctrl+right)
- Seat height, forward or back, left or right, in steps of 1 cm
- Horizon lock: off, or 10 to 100 %
- Panel follows the head
- Menu width in the headset, in case the menu looks too wide or too narrow
- Centring also resets tilt
The panel also shows the frame rate, missed frames, the time the graphics card
needs for a frame, whether the video memory is full and whether a part of the fix
does not fit your version of the game. If the time gets close to the limit it turns
orange.

IMPORTANT: OFFLINE USE ONLY
The fix has not been tested in multiplayer. It replaces a game file and changes
game code in memory, which the game's anti-cheat could object to. Please run
uninstall_vrpatch.bat before you race online and install_vrpatch.bat again
afterwards.

TESTED WITH
Game version 2.4.0.1, RTX 5090, Pimax Dream Air with Pimax OpenXR, 3440x1440
monitor, Simagic Alpha Ultimate, Simucube ActivePedal. Other hardware and game
versions are untested.
After a game update the fix may have to be installed again or may stop working
until it is updated.
If a part does not fit the game version it is skipped (see the log).

INSTALLATION
1. Close the game.
2. Extract all files from this archive into the x64 folder of the game, e.g.
   ...\steamapps\common\Project Motor Racing\x64
3. Run install_vrpatch.bat there.
The original openxr_loader.dll is kept as openxr_loader_orig.dll.

UPDATE FROM AN OLDER VERSION
Close the game, extract all files over the old ones and run install_vrpatch.bat
again. Your settings in pmr_vr_fix.ini are kept, new ones use their default values.
To start again with the defaults, delete pmr_vr_fix.ini and run install_vrpatch.bat.

UNINSTALL
Close the game and run uninstall_vrpatch.bat in the x64 folder.

DLSS IN VR (NVIDIA RTX only)
DLSS is not switched on by the installer. Press Ctrl+Enter while driving, go to
the page "Picture" with Ctrl+page down, then to "DLSS", and choose a mode. The
picture is rebuilt about one second later, which causes a short stutter, so
better do it in the pits.
"as set in the game" gives the control back to the game. Editing game.xml and
settings.xml by hand, as in version 1.0, is no longer necessary.
"Ultra Quality" is a step between Quality and DLAA that the game itself does not
have. It renders 77 % of the width and height (Quality 67 %, DLAA 100 %). On a
5090 it held 90 fps at 5264x2708 per eye. You can change the value with
DlssUltraScale in pmr_vr_fix.ini (70 to 95).
DLAA looks best, but costs a lot: on a 5090 it did not hold 90 fps at 5264x2708
per eye. With quad views it did (see below).
Leave DLSS Frame Generation off in VR. It does not help in the headset and
costs performance.

SHARPNESS, TEXTURES AND COLOURS (optional, off by default)
- Sharpness needs DLSS or DLAA. It cost about 0.3 ms per frame on a 5090.
- Texture detail uses finer versions of the textures than the game does with
  DLSS, for example for asphalt and signs. If something shimmers, go back a step.
  It needs DLSS as well.
- Brightness, contrast and saturation are applied to the finished picture of each
  eye. As long as all three are at 100 % nothing is changed and nothing is
  calculated.

EFFECTS THAT FOLLOW YOUR EYES (optional, off by default)
Made for headsets with eye tracking. They need DLSS or DLAA.
- Light adaptation: like your eyes, the picture adapts to what you look at. The
  dark interior gets brighter, the bright road a bit darker. Without eye tracking
  the middle of the view counts.
- Depth of field: what is much nearer or farther than the thing you look at gets
  slightly blurred, as with real eyes. 100 % is realistic, 30 to 40 % is a good
  start. It only works with eye tracking.

FOVEATED RENDERING (optional, off by default)
Shades the picture in full detail only where you look and coarser further out.
- With eye tracking the zones follow your eyes, if the headset offers
  XR_EXT_eye_gaze_interaction to OpenXR games. Switch eye tracking on in the
  software of your headset. Without it, a larger fixed zone in the middle is used.
- Needs DLSS or DLAA, so an NVIDIA RTX card.
- Do not expect much: with the "Balanced" preset about 80 % fewer pixels are
  shaded, but on a 5090 this saved only 8-9 % of the GPU time, because
  DLSS, shadows and effects cost the same as before.
- After quick eye movements the new spot can need a moment to become sharp. If
  that bothers you, use the "Quality" preset or make the zones larger.
- While the panel is open, rings show the zones: green = full detail,
  red = half detail, blue = fixed zones.

QUAD VIEWS BY SELE81 (optional, off by default)
All credit for the quad views goes to Sele81. They come from his mod "PMR Quad
Views" and are built in here under its MIT License:
https://github.com/Sele81/pmr-quad-views
The game draws four pictures instead of two: the surroundings of both eyes with few
pixels, and a small, very sharp picture per eye that follows your eyes. This makes
DLAA affordable: on a 5090 at 5264x2708 per eye the graphics card needed about 7 ms
per frame (sharp part 35 x 43 %).
- Needs an NVIDIA RTX card and exactly game version 2.4.0.1. Eye tracking is
  recommended, without it the sharp part stays in the centre.
- Switch it on with "Method" on the page "Foveated". No restart is needed: about one
  second later the picture is rebuilt, which causes a short stutter. The same
  happens when you change the size of the sharp part, so better do it in the pits.
- Quad views hand two layers to the headset: the surroundings and the sharp part.
  SteamVR does not keep the second one in its place when you move your head, the
  picture bounces. With SteamVR the fix therefore puts both together into one picture
  per eye first. That costs a little speed and video memory. "One picture for the
  headset" on the page "Foveated" switches this on or off. If the picture bounces with
  another headset software, try "yes".
- When you enter the car, the picture is blurry for the first 2 to 3 seconds.
- While the page is open, coloured lines in the picture show what the values mean:
  green = sharp part, orange = its new size, yellow = soft edge, blue = dead zone,
  red = your gaze.
- "Sharp part, higher or lower" moves it relative to your gaze, so that for example
  the dashboard stays sharp while you look at the road. Increase the height as well.
- Quad views have their own DLSS mode and models (page "Picture"). They start with
  DLAA. If you switch quad views off, your normal DLSS settings come back.
- They need more processor time than two pictures. If frames are missed although
  the graphics card has time left, switch the mirrors off or lower the object
  details of the game.
Do not install this fix together with the separate mod "PMR Quad Views": both
replace the same file.

HORIZON LOCK (optional, off by default)
The game ties your view to the car: when it dives under braking, squats when you
accelerate or jumps over a kerb, the whole world tilts. In a real car your head stays
level by itself. With the horizon lock the world stays level and the car moves around
you instead.
- Press Ctrl+Enter while driving, page "General", line "Horizon lock". 100 % takes the
  tilt out completely, lower values only a part of it.
- It works up/down and sideways, so also on hills and in banked corners.
- If the car rolls over, the lock fades out and your view tilts with the car.
- Try which value feels best to you. If you feel unwell with it, lower it or switch
  it off.

VIRTUAL MIRROR (optional, off by default)
The game has a virtual mirror for the monitor, but does not show it in VR. This one
is made for the headset: it stays at its place in the car like a real mirror and
also works in cars without a mirror inside, and if the other mirrors are off.
- Switch it on while driving, on the page "Virtual mirror". It appears as soon as
  you are in the car.
- It is a flat picture, the same for both eyes. So it is calculated only once per
  frame, but it still is one more picture. If frames are missed, switch it off.
- It covers whatever is behind it, for example a pillar or a hand, because it is
  drawn on top of the finished picture.

FEWER OPPONENTS (optional, off by default)
The game draws every car it can see. In a full field, above all at the start, that
costs time. On the page "Cars" you can choose that only the nearest ones are drawn.
- The others keep racing as usual, they are only invisible. Their smoke, exhaust
  flames and shadows are left out as well. They appear as soon as they are among the
  nearest ones.
- Closer than 20 m everyone is drawn, whatever you have chosen, so there is never an
  invisible car next to you.
- Your view and the mirrors are counted separately.
- The light of invisible cars at night has not been tested.

FPS, CPU AND GPU DISPLAY (optional, off by default)
A small line in the headset, for example "90 fps  CPU 34 %  GPU 68 %", renewed once
per second. Switch it on on the page "FPS" and move it into any corner.
- The fps are green as long as the headset gets all of its frames, otherwise orange.
- CPU is the average of all cores. A single busy core can already slow the game down,
  even at 30 %.
- GPU comes from the NVIDIA driver. With other cards it is calculated from the time
  per frame.

PICTURE ON THE MONITOR
While you drive in VR the game shows the picture of the left eye on the monitor. For
many headsets it is nearly a square, with black bars beside it.
- "Fills the window" on the page "Monitor" removes the bars without distorting the
  picture. Instead something at the top and at the bottom is cut off. You can choose
  which part stays visible.
- "Joined from both eyes" makes the picture wider: the left eye, and at the right what
  only the right eye can see. So less is cut off at the top and at the bottom.
  With "automatic" the fix uses the distance of every point, so that near and far
  things fit together. That needs DLSS or DLAA, otherwise only far things fit.
- "Calm picture" evens out small movements of your head, so that viewers do not get
  dizzy. The monitor shows a part of the picture of the left eye, a bit zoomed in,
  and this part moves against your head. It always fills the window. "Joined from both
  eyes" does nothing meanwhile. In the headset nothing changes. Stronger is calmer,
  but also zoomed in a bit more.
- With quad views the monitor would only show the coarse surroundings, slightly
  squeezed. The fix corrects the shape and puts the sharp part in. On a 5090 this
  cost roughly half a millisecond per frame. If you do not need it, switch "Monitor:
  sharp part of quad views" off.
- The settings panel, the FPS display and the virtual mirror are only visible in the
  headset, not on the monitor.

SEATING HEIGHT
The height is reset together with the position:
- at the start of a race, if recentring at race start is switched on in the
  VR settings of the game
- whenever you press the key for "Reset Head Tracking" in the game's controls
Sit in your normal driving position at that moment.
If that is not possible on your system, use "Centre the view now" in the settings
panel. There you can also move the seat, for example if you sit too low.
The recentre button of your headset works as well, if the headset reports it to
the game. If you sit in the wrong place afterwards, press "Reset Head Tracking".

OPTIONAL: RESETTING THE TILT
"Centring also resets tilt" in the settings panel (TiltReset in pmr_vr_fix.ini)
also resets the up/down tilt of your head, or the sideways tilt as well, when the
view is centred. It is off by default: the whole world is tilted by the angle
your head has at that moment, so hold your head level. A crooked horizon can
cause motion sickness.
In the first 12 seconds of a race the previous tilt is kept, and tilts of more
than 20 degrees are ignored.

SETTINGS AND LOG
pmr_vr_fix.ini  your settings. Every fix can be switched off separately, e.g. SrgbFix=0
                if the colours were already right on your headset and now look washed out
pmr_vr_fix_default.ini  the defaults, copied by install_vrpatch.bat if you have no
                pmr_vr_fix.ini yet
pmr_vr_fix.log  shows which fixes are active, plus FPS and frame times

HOW IT WORKS
The DLL passes all OpenXR calls on to the game's own loader. Game code is only
changed in memory while the game is running, never on disk. No game files are
included. The source code is in the "pmr_vr_fix_source" folder.

CREDITS
Quad views: Sele81, https://github.com/Sele81/pmr-quad-views

Not affiliated with Straight4 Studios, GIANTS Software, NVIDIA or Pimax.
Use at your own risk. License: MIT, see LICENSE_vrpatch.txt. The quad views are
Copyright (c) 2026 Sele81, MIT License, see LICENSE_quadviews.txt.

CHANGES
1.8  New: horizon lock, the world stays level when the car brakes, accelerates or jumps
     over kerbs, adjustable from 0 to 100 % (optional)
     New: calm picture on the monitor, evens out small movements of your head, for
     streams and videos (optional)
     The page "Display" is now split into "FPS" and "Monitor"
     An update keeps your settings, the installer no longer replaces pmr_vr_fix.ini
1.7  Quad views with SteamVR: the picture bounced or flickered. Now both layers are put
     together into one picture per eye first (automatic with SteamVR)
     New: the picture on the monitor can be joined from both eyes and gets wider, for
     streams and videos (optional)
1.6  New: virtual mirror, a wide mirror that floats in the car (optional)
     New: draw only the nearest opponents, in view and in the mirrors (optional)
     New: small display with fps and the load of CPU and GPU (optional)
     New: the picture on the monitor can fill the window, for streams and videos
     With quad views the monitor shows the right shape and the sharp part
     Fixed: a seat position lower, further back or to the left was lost when the
     game was started again
1.5  Quad views by Sele81, can be switched on and adjusted while driving
     No more hard edge in the light of headlights and other lamps
     Light adaptation and depth of field that follow your eyes (eye tracking)
     Mirrors can be adjusted in the panel, saved per car, and switched on or off
     Seat position and "Centre the view now" in the settings panel
     Recentring with the button of the headset no longer puts you in the wrong
     place, if the headset reports it
     Eye tracking can be switched off
     The panel warns when the video memory is full
     The installer no longer replaces the original file of the game when another
     mod is installed
     (1.4 was only a test version and never released)
1.3  Sharpness, texture detail, brightness, contrast and saturation in the panel
     The menu on the monitor is no longer squeezed in VR (wider than 16:9)
     The menu is no longer limited to 60 fps in VR
     Less processor work per frame (shadow object of the second eye)
     The panel has pages, follows your head, becomes transparent while you change
     something and shows the time the graphics card needs
1.2  Much less stutter at the start of a drive and when the view changes
     New DLSS mode "Ultra Quality" between Quality and DLAA
     Opening the settings panel for the first time no longer causes a stutter
     The key for the settings panel can be changed (PanelKey)
     Foveated rendering no longer delays frames when the view changes
1.1  Settings panel in the headset (Ctrl+Enter while driving)
     DLSS mode and DLSS model can be chosen in VR, no more editing of files
     Optional foveated rendering, with eye tracking if the headset supports it
     The fix for small stutters now also works without DLSS
1.0  First public release
