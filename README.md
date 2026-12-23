<div align="center">

<img src="sce_sys/icon0.png" width="128" alt="JuiceBox">

# JuiceBox

**A native Juice WRLD fan music player for the PS4.**

[![Release](https://img.shields.io/github/v/release/kazunull/JuiceBox?style=for-the-badge&color=2bd9b0&label=release)](https://github.com/kazunull/JuiceBox/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/kazunull/JuiceBox/total?style=for-the-badge&color=2bd9b0)](https://github.com/kazunull/JuiceBox/releases)
![Platform](https://img.shields.io/badge/platform-PS4%20homebrew-1f6feb?style=for-the-badge)
![Languages](https://img.shields.io/badge/languages-EN%20%7C%20DE-8957e5?style=for-the-badge)
[![License](https://img.shields.io/badge/license-GPL--3.0-d29922?style=for-the-badge)](LICENSE)

### [⬇ Download the latest PKG](https://github.com/kazunull/JuiceBox/releases/latest)

<img src="screenshots/home.jpg" alt="JuiceBox home screen">

</div>

## Features

- 🔊 **Background playback** — the music keeps playing in the home menu and when you launch a game (FW 14.02, opt-in)
- 🎵 **Library** with albums, search, tracker and daily charts
- 📻 **999 FM** live radio and Auto-DJ with synced lyrics
- 💬 **Live chat** with level badges and stickers, moderated automatically
- ❤️ **Favorites**, playlists, downloads and USB export
- 👑 **Weekly Cup** — one quiz round per day, leaderboard, medals and a crown for the winner
- 🃏 **999 Collection** — 300 song cards in four tiers, packs every day, for cup medals and every 5 levels
- 🏆 **999 Mode** with quiz, levels and party voting
- 🌍 **English and German**

## Screenshots

<table>
<tr>
<td width="50%" valign="top">
<img src="screenshots/np.jpg" alt="Synced lyrics">
<br><b>Synced lyrics</b><br>
<sub>Full-screen Now Playing that follows the song word by word.</sub>
</td>
<td width="50%" valign="top">
<img src="screenshots/chat_panel.jpg" alt="999 FM with live chat">
<br><b>999 FM with live chat</b><br>
<sub>Listen to the radio and chat right next to it, with level badges.</sub>
</td>
</tr>
<tr>
<td width="50%" valign="top">
<img src="screenshots/chat_keys.jpg" alt="Chat keyboard and stickers">
<br><b>Chat keyboard and stickers</b><br>
<sub>Controller keyboard in English or German, stickers unlock with your level.</sub>
</td>
<td width="50%" valign="top">
<img src="screenshots/favorites.jpg" alt="Favorites">
<br><b>Favorites</b><br>
<sub>Everything you hearted, in one list.</sub>
</td>
</tr>
<tr>
<td width="50%" valign="top">
<img src="screenshots/level.jpg" alt="Levels and stickers">
<br><b>Levels and stickers</b><br>
<sub>Earn XP, collect badges, unlock 18 stickers.</sub>
</td>
<td width="50%" valign="top">
<img src="screenshots/extras.jpg" alt="999 Mode">
<br><b>999 Mode</b><br>
<sub>Guess the song, Weekly Cup, 999 Collection, packs and more.</sub>
</td>
</tr>
<tr>
<td width="50%" valign="top">
<img src="screenshots/cup.jpg" alt="Weekly Cup">
<br><b>Weekly Cup</b><br>
<sub>The same 10 songs for everyone each day. Medals bring XP and card packs.</sub>
</td>
<td width="50%" valign="top">
<img src="screenshots/cards.jpg" alt="999 Collection">
<br><b>999 Collection</b><br>
<sub>Collect 300 song cards, from Common to Legendary.</sub>
</td>
</tr>
</table>

<sub>Screenshots are rendered with sample data.</sub>

## Stickers

<p align="center">
<img src="assets/images/emb_emoji_01.png" width="44" alt=""> <img src="assets/images/emb_emoji_02.png" width="44" alt=""> <img src="assets/images/emb_emoji_03.png" width="44" alt=""> <img src="assets/images/emb_emoji_04.png" width="44" alt=""> <img src="assets/images/emb_emoji_05.png" width="44" alt=""> <img src="assets/images/emb_emoji_06.png" width="44" alt=""> <img src="assets/images/emb_emoji_07.png" width="44" alt=""> <img src="assets/images/emb_emoji_08.png" width="44" alt=""> <img src="assets/images/emb_emoji_09.png" width="44" alt="">
<img src="assets/images/emb_emoji_10.png" width="44" alt=""> <img src="assets/images/emb_emoji_11.png" width="44" alt=""> <img src="assets/images/emb_emoji_12.png" width="44" alt=""> <img src="assets/images/emb_emoji_13.png" width="44" alt=""> <img src="assets/images/emb_emoji_14.png" width="44" alt=""> <img src="assets/images/emb_emoji_15.png" width="44" alt=""> <img src="assets/images/emb_emoji_16.png" width="44" alt=""> <img src="assets/images/emb_emoji_17.png" width="44" alt=""> <img src="assets/images/emb_emoji_18.png" width="44" alt="">
</p>

## Installation

1. Jailbroken PS4 with a homebrew enabler such as GoldHEN.
2. Download `JuiceBox-x.xx.pkg` from the [releases page](https://github.com/kazunull/JuiceBox/releases/latest).
3. Install it with the Package Installer. Delete older test versions first.
4. Start JuiceBox with an internet connection.

## Background playback

Since 1.03 the music keeps playing when you leave the app — in the home menu and when you launch a game. **Confirmed working on firmware 14.02.**

It is **opt-in** and **off by default**, because it sets system credentials on JuiceBox's own process so the console's audio server accepts it as a background music source:

- To enable it, set **Settings → Background playback** to ON and restart JuiceBox. Switch it off the same way.
- The patch lives in **RAM only**, on JuiceBox's own process — no writes to flash or system files, and no system process is modified. A reboot reverts everything.
- Requires GoldHEN (it provides the `kexec` entry point used to set the credentials).

## Build

Requires Windows, the [OpenOrbis toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain), LLVM, MSYS2 `make` and Python 3.

1. Copy `sce_module/` and `sce_sys/about/right.sprx` from a toolchain sample into the project folder.
2. Run `powershell -ExecutionPolicy Bypass -File ps4/build.ps1`. The PKG ends up in `dist/`.

## Chat rules

Be respectful. No spam, links or personal data. Insults are blocked automatically, repeated violations mute or ban the account. The server stores your nickname, messages, level, cup results, cards and a random installation ID, which limits the Weekly Cup to one account per PS4 each week. IP addresses are kept temporarily for spam protection (up to 30 days for song reports).

## License

Open source under the [GNU GPL v3.0](LICENSE): you may use, change and share the code, as long as your version stays open under the same license and keeps the copyright notice.

The license covers the program code. Artwork, stickers, fonts and third-party components keep their own rights. The official chat server is a separate service and only accepts official builds.

Unofficial fan project, not affiliated with or endorsed by the artist's estate or label. Music, covers and lyrics come from third-party fan services and belong to their respective rights holders.

## Credits

[OpenOrbis](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) ·
[GoldHEN Plugins SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK) ·
[dr_mp3](https://github.com/mackron/dr_libs) ·
[stb](https://github.com/nothings/stb) ·
Fonts Barlow, Figtree and Kalam (SIL Open Font License)

I built this project with the help of AI tools.

<div align="center"><sub>Made by <a href="https://github.com/kazunull">KazuNull</a> · 999 forever</sub></div>
