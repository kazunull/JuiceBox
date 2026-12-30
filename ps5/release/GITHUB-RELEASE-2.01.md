JuiceBox 2.01 for PS5. PS4 users: get [JuiceBox 2.0 for PS4](https://github.com/kazunull/JuiceBox/releases/tag/v2.00).

## New in 2.01

- **Updates download themselves.** JuiceBox looks for a new version shortly after the start, downloads it to `/data/pkgs` in the background and verifies it. You install it yourself with the Package Installer in the nexHEN Toolbox.
- **Fixed:** songs with "Remix" or similar words in the title are no longer muted on the live radio. Only songs that were blocked after reports are muted.
- **Radio:** songs until the DJ, a note while the DJ is talking, listener votes with the time left, and a hint when one of your favorites is up next.

**Coming from 2.0?** Download this version once by hand. 2.0 only shows a note, the automatic download starts with 2.01.

## Installation

Load your jailbreak with kstuff, close JuiceBox, then use **one** of the two ways:

- **PKG:** install `JuiceBox-PS5-2.01.pkg` with a PS5 package installer (tested with nexHEN), right over 2.0. Your favorites, playlists, level and downloads stay.
- **Folder:** unzip `JuiceBox-PS5-2.01.zip` and copy the folder `PPSA99150` to `/data/homebrew/` on the console. Requires ShadowMountPlus, details are in `INSTALL.txt`.

Do not use both at once. Before you switch from the folder to the PKG, make a backup in the app, remove the folder from `/data/homebrew/` and delete JuiceBox from the home screen.

Tested on firmware **14.42** only.

## Good to know

- No background playback on PS5: the music stops when you leave the app.
- Close JuiceBox before you put the console into rest mode.
- Found a bug? Go to **Settings → System & help → Report a problem** in the app or open an issue here.

## License

GNU GPL v3.0. The source code of this version is in the folder [`ps5`](https://github.com/kazunull/JuiceBox/tree/v2.01-ps5/ps5).
