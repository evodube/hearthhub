Hearthhub - one key for all of evodube's menus
==============================================

Press F3 (on a controller: hold LB, press D-pad Up) and a small launcher comes up with every mod that has joined:
Hearthsworn, Hearthquill, Hearthframe, Hearthshop, Hearthsong and Skyrim Songs. Pick one (mouse, arrow keys + Enter,
the number keys, or the D-pad + A) and its menu opens. Esc, Backspace or the key again closes it.

While a mod is in the launcher, its own key is switched off, so all your hotkeys are free again. Untick it in
SKSE Menu Framework > Hearthhub > Settings and it leaves the launcher, its own key working as before.

Requirements: SKSE64 and Address Library for SKSE Plugins. Skyrim SE 1.5.97, AE 1.6.x and 1.7.x (Steam and GOG).
Optional: Magelight UI (the launcher is then its page, in the Dear Diary look; without it a simpler one is drawn).
Optional: SKSE Menu Framework (the settings page). Without it, the settings are in Data\SKSE\Plugins\Hearthhub.ini.

Each mod needs its version with Hearthhub support. Without Hearthhub, every mod works exactly as before.

For mod authors: HearthhubAPI.h (in this folder) is the one header to copy into your plugin to join.

Log: Documents\My Games\Skyrim Special Edition\SKSE\Hearthhub.log
Licence: GPL-3.0 (LICENSE.txt). Fonts: Cinzel, Inter and Barlow Condensed, SIL Open Font License (Fonts\OFL-*.txt,
Data\Magelight\Hearthhub\fonts\OFL-BarlowCondensed.txt). Magelight UI's API header: MIT.
