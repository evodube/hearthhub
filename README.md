# Hearthhub

One key for all of evodube's menus in Skyrim Special Edition (SE 1.5.97, AE 1.6.x and 1.7.x, Steam and GOG).

Press **F3** (controller: hold **LB**, press **D-pad Up**) and a launcher lists every mod that has joined. Pick one and its
menu opens. With **Magelight UI** installed the launcher is a Magelight page in the Dear Diary
look (`assets/magelight/Hearthhub/views/launcher`, previewable in a browser); without it, a simpler ImGui one is drawn.
While a mod is in the launcher its own key is switched off; untick it in SKSE Menu Framework
(Hearthhub > Settings) and its own key works again.

Joined so far: Hearthsworn (guild ledger), Hearthquill (writing desk), Hearthframe (gallery), Hearthshop (ledger),
Hearthsong (widget, cursor, settings), Skyrim Songs (take out your instrument), Thane Lord (the rolls), Hearthwardrobe
(wardrobe).

## Joining from another mod

Copy [`include/HearthhubAPI.h`](include/HearthhubAPI.h) into the plugin and register at `kPostLoad`; see the header's
comment for a complete example. Nothing to link: the header looks Hearthhub.dll up at run time, and without it the mod
works as it always did.

- `Open` (main thread): open the menu; return false if it can't open now (the player is told).
- `IsOpen` / `Close` (optional): the launcher key closes a joined menu that's open.
- `SetNativeKeyEnabled` (optional, any thread): `false` while the player keeps the entry in the launcher; the mod then
  ignores its own key. Memory only: nothing is written to the mod's INI.
- `Flag_Toggle`: for switches (show / hide a widget) rather than menus.
- Several entries with the same `modName` are grouped: the launcher shows the mod, then its entries.

## Build

GitHub Actions compiles every push (`.github/workflows/build.yml`). The installable package goes to the `dist` branch
only when the workflow is run by hand or a commit message says `[dist]`.

Licence: GPL-3.0 (LICENSE.txt). The API header may be used by any mod under any licence.
