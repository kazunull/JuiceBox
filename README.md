<div align="center">

<img src="sce_sys/icon0.png" width="128" alt="JuiceBox">

# JuiceBox

**A native Juice WRLD fan music player for PS4 and PS5.**

[![Release](https://img.shields.io/github/v/release/kazunull/JuiceBox?style=for-the-badge&color=2bd9b0&label=release)](https://github.com/kazunull/JuiceBox/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/kazunull/JuiceBox/total?style=for-the-badge&color=2bd9b0)](https://github.com/kazunull/JuiceBox/releases)
![Platform](https://img.shields.io/badge/platform-PS4%20%7C%20PS5%20homebrew-1f6feb?style=for-the-badge)
![Languages](https://img.shields.io/badge/languages-EN%20%7C%20DE%20%7C%20FR%20%7C%20ES%20%7C%20RU-8957e5?style=for-the-badge)
[![License](https://img.shields.io/badge/license-GPL--3.0-d29922?style=for-the-badge)](LICENSE)

### [⬇ PS4: version 2.0](https://github.com/kazunull/JuiceBox/releases/tag/v2.00) · [⬇ PS5: version 2.01](https://github.com/kazunull/JuiceBox/releases/tag/v2.01-ps5)

<img src="screenshots/ps5/home.jpg" alt="JuiceBox 2.0 home screen">

</div>

## New in version 2.0

The same completely new look on both consoles. Tested on PS4 firmware 14.02 and PS5 firmware 14.42.

- 🏠 **New home screen** with song of the day, new songs, daily charts and, with Square on the welcome card, the latest live chat message
- 🧭 **Discover** — news, timeline, eras, top lists, snippets, cover gallery, comments and your own listening stats
- 🧩 **999 GRID** — a block puzzle with your music
- 🎨 **Six color themes** and an animated background
- 🎚️ **Crossfade** between songs, plus backup and restore for favorites, playlists and level
- 🗳️ **Radio** — listener votes with time left, songs until the DJ and a hint when one of your favorites is up next
- 🔄 **Updates download themselves** after the start, to `/data/pkg` on PS4 and `/data/pkgs` on PS5 (from 2.01). You install them yourself
- 🌍 **Five languages** — English, German, French, Spanish and Russian

<table>
<tr>
<td width="50%"><img src="screenshots/ps5/radio_chat.jpg" alt="999 FM with live chat"><br><b>999 FM with live chat</b></td>
<td width="50%"><img src="screenshots/ps5/grid.jpg" alt="999 GRID"><br><b>999 GRID</b></td>
</tr>
<tr>
<td width="50%"><img src="screenshots/ps5/card_packs.jpg" alt="Card packs"><br><b>Card packs</b></td>
<td width="50%"><img src="screenshots/ps5/weekly_cup.jpg" alt="Weekly Cup"><br><b>Weekly Cup</b></td>
</tr>
<tr>
<td width="50%"><img src="screenshots/ps5/designs.jpg" alt="Color themes"><br><b>Color themes</b></td>
<td width="50%"><img src="screenshots/ps5/level.jpg" alt="Levels and stickers"><br><b>Levels and stickers</b></td>
</tr>
</table>

<sub>Screenshots are rendered with sample data.</sub>

## Features

- 🔊 **Background playback** — the music keeps playing in the home menu and when you launch a game (PS4 only, FW 14.02, opt-in)
- 🎵 **Library** with albums, search, tracker and daily charts
- 📻 **999 FM** live radio and Auto-DJ with synced lyrics
- 💬 **Live chat** with level badges and stickers, moderated automatically
- ❤️ **Favorites**, playlists, downloads and, on PS4, USB export
- 👑 **Weekly Cup** — one quiz round per day, leaderboard, medals and a crown for the winner
- 🃏 **999 Collection** — 300 song cards in four tiers, packs every day, for cup medals and every 5 levels
- 🏆 **999 Mode** with quiz, levels and party voting

## Stickers

<p align="center">
<img src="assets/images/emb_emoji_01.png" width="44" alt=""> <img src="assets/images/emb_emoji_02.png" width="44" alt=""> <img src="assets/images/emb_emoji_03.png" width="44" alt=""> <img src="assets/images/emb_emoji_04.png" width="44" alt=""> <img src="assets/images/emb_emoji_05.png" width="44" alt=""> <img src="assets/images/emb_emoji_06.png" width="44" alt=""> <img src="assets/images/emb_emoji_07.png" width="44" alt=""> <img src="assets/images/emb_emoji_08.png" width="44" alt=""> <img src="assets/images/emb_emoji_09.png" width="44" alt="">
<img src="assets/images/emb_emoji_10.png" width="44" alt=""> <img src="assets/images/emb_emoji_11.png" width="44" alt=""> <img src="assets/images/emb_emoji_12.png" width="44" alt=""> <img src="assets/images/emb_emoji_13.png" width="44" alt=""> <img src="assets/images/emb_emoji_14.png" width="44" alt=""> <img src="assets/images/emb_emoji_15.png" width="44" alt=""> <img src="assets/images/emb_emoji_16.png" width="44" alt=""> <img src="assets/images/emb_emoji_17.png" width="44" alt=""> <img src="assets/images/emb_emoji_18.png" width="44" alt="">
</p>

## Installation on PS4

1. Jailbroken PS4 with a homebrew enabler such as GoldHEN.
2. Download `JuiceBox-2.00.pkg` from [version 2.0](https://github.com/kazunull/JuiceBox/releases/tag/v2.00).
3. Install it with the Package Installer, right over 1.04. Your profiles, favorites and downloads stay.
4. Start JuiceBox with an internet connection.

Versions before 2.0 can no longer use the live chat.

## Installation on PS5

Requires a jailbroken PS5 with kstuff loaded. Tested on firmware 14.42 only. Get the files from the [PS5 release](https://github.com/kazunull/JuiceBox/releases/tag/v2.01-ps5) and use **one** of the two ways:

- **PKG:** install `JuiceBox-PS5-2.01.pkg` with a PS5 package installer (tested with nexHEN).
- **Folder:** unzip `JuiceBox-PS5-2.01.zip` and copy the folder `PPSA99150` to `/data/homebrew/` on the console. Requires ShadowMountPlus.

Do not use both at once. Before you switch from the folder to the PKG, make a backup in **Settings → Music & storage**, remove the folder from `/data/homebrew/` and delete JuiceBox from the home screen.

Start JuiceBox with an internet connection.

There is no background playback on PS5: the music stops when you leave the app. Close JuiceBox before you put the console into rest mode.

## Background playback (PS4)

Since 1.03 the music keeps playing when you leave the app — in the home menu and when you launch a game. **Confirmed working on firmware 14.02.**

It is **opt-in** and **off by default**, because it sets system credentials on JuiceBox's own process so the console's audio server accepts it as a background music source:

- To enable it, set **Settings → Playback → Background playback** to ON and restart JuiceBox. Switch it off the same way.
- The patch lives in **RAM only**, on JuiceBox's own process — no writes to flash or system files, and no system process is modified. A reboot reverts everything.
- Requires GoldHEN (it provides the `kexec` entry point used to set the credentials).

## Build

**PS4:** requires Windows, the [OpenOrbis toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain), LLVM, MSYS2 `make` and Python 3.

1. Copy `sce_module/` and `sce_sys/about/right.sprx` from a toolchain sample into the project folder.
2. Run `powershell -ExecutionPolicy Bypass -File ps4/build.ps1`. The PKG ends up in `dist/`.

**PS5:** requires Windows, the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk), LLVM, MSYS2 `make`, Python 3.10 or newer and the native tool from [ps5-native-app-boilerplate](https://github.com/BlackBearRevived/ps5-native-app-boilerplate). Run `powershell -ExecutionPolicy Bypass -File ps5/build.ps1`, details are in [`ps5/README.md`](ps5/README.md).

## Chat rules

Be respectful. No spam, links or personal data. Insults are blocked automatically, repeated violations mute or ban the account. The server stores your nickname, messages, level, cup results, cards and a random installation ID, which limits the Weekly Cup to one account per installation each week. Bug and song reports are stored with what you write. IP addresses are used only for spam protection and moderation and are kept no longer than that needs.

## License

Open source under the [GNU GPL v3.0](LICENSE): you may use, change and share the code, as long as your version stays open under the same license and keeps the copyright notice.

The license covers the program code. Artwork, stickers, fonts and third-party components keep their own rights. The official chat server is a separate service and only accepts official builds.

Unofficial fan project, not affiliated with or endorsed by the artist's estate or label. Music, covers and lyrics come from third-party fan services and belong to their respective rights holders.

## Credits

[OpenOrbis](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) ·
[GoldHEN Plugins SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK) ·
[PS5 payload SDK](https://github.com/ps5-payload-dev/sdk) ·
[ps5-native-app-boilerplate](https://github.com/BlackBearRevived/ps5-native-app-boilerplate) ·
[dr_mp3](https://github.com/mackron/dr_libs) ·
[stb](https://github.com/nothings/stb) ·
Fonts Barlow, Figtree, Kalam and Montserrat (SIL Open Font License)

I built this project with the help of AI tools.

<div align="center"><sub>Made by <a href="https://github.com/kazunull">KazuNull</a> · 999 forever</sub></div>
