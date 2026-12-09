# Self Radio

<p align="center"><img src="assets/logo.png" width="220" alt="Self Radio"></p>

Your own music as a real station in the GTA VI car radio, like Self Radio in GTA V.

Drop some mp3s in a folder and **Self Radio** shows up in the radio list next to the other stations, with its own tile. Pick it and your songs play. Under the station name you get the title and artist, the same way the game shows them for its own stations.

- Its own tile and name in the radio list
- The radio stays on when you switch to it
- It keeps playing in the background like a real station. Switch away for a minute, come back, and the song has moved on.
- Shuffles your songs and picks up partway through a song when the game starts, like the game's stations do
- mp3, wav and flac, and folders inside the music folder work too
- Reads the title and artist from the song's tags, or from the file name

## What you need

- GTA VI, Xbox build **1.0.2.1**, running through [LarpCity](https://github.com/larpcity/larp) with ViceHook in `Larp\mods`
- Windows 10 or 11

The game files the installer patches have to match that build exactly. If they don't, the installer stops before changing anything.

## Install

1. Close the game.
2. Download this repo (**Code > Download ZIP**) and unzip it anywhere.
3. Run **`install.cmd`**.
   - It finds your Larp folder by itself if it can. If not, it asks you to paste the path: that's the folder with `bin\larp.exe` and `game-dir.txt` in it.
   - It reads your game folder from `game-dir.txt`.
4. Put your songs in `Larp\mods\SelfRadio\music`.
5. Start the game, get in a car and give it about 30 seconds. Self Radio then shows up in the radio list.

### What the installer changes

| | |
|---|---|
| `Larp\mods\SelfRadio.asi` | the mod |
| `Larp\mods\SelfRadio\` | font, settings, your music folder, backups |
| `data.rpf` | 1,474 bytes: gives the station its tile and name in the radio list |
| `data\ttdb\ui\ttdb_ui.ttpf` | adds the Self Radio logo picture |
| `audio.rpf` | one hidden, unused station's track is replaced with silence, so the game has something to "play" and keeps the radio on |

Every change is checked before and after it's made, and the original bytes are saved first. Nothing gets downloaded. The patch data is in the `patch` folder.

## Naming your songs

If a song has ID3 tags, those are used. If not, the file name is used, written as **Title - Artist**:

```
Whiplash - Hank Levy.mp3
```

That shows in game as **WHIPLASH** with **HANK LEVY** under it.

New songs are picked up while the game is running. No restart needed.

## Keys

| Key | |
|---|---|
| End | turn Self Radio on or off without using the radio list |
| Page Down | next song |
| Page Up | previous song |
| Num + / Num - | volume |

You can change all of these in `Larp\mods\SelfRadio\settings.ini`.

## Settings

`Larp\mods\SelfRadio\settings.ini` is made the first time the game runs with the mod.

| Setting | Default | |
|---|---|---|
| `station` | Self Radio | the name in the radio list (12 letters at most) |
| `play_when_radio_off` | 0 | 1 = also play when the car radio is turned off |
| `volume` | 80 | 0 to 100 |
| `shuffle` | 1 | 0 = play in file name order |
| `toggle_key`, `next_key`, `previous_key`, `volume_up_key`, `volume_down_key` | End, PageDown, PageUp, Num+, Num- | key names like `F7`, `Home`, `Num5` or a letter |
| `text_y`, `text_gap`, `text_size` | 0.235, 0.0253, 0.029 | where the song name sits under the radio list |
| `radio_list_ms` | 2600 | how long the song name stays after your last press in the radio list |

## Uninstall

Close the game and run **`uninstall.cmd`**. It puts the three game files back exactly how they were and removes `SelfRadio.asi`. Your music and settings stay in `Larp\mods\SelfRadio` in case you want them later.

## Good to know

- The station Self Radio uses is one of the game's hidden stations. Its one track is never on the radio list, but if a mission plays it somewhere, that spot will be quiet.
- The tile picture takes the slot of **Thrillbilly Mud Club Radio**, which is also hidden. If the story ever unlocks it, it won't have a picture.
- The mod doesn't touch your save.

## Building it yourself

Open a **x64 Native Tools / Developer PowerShell for Visual Studio** in the repo folder and run:

```
.\build.ps1
```

That builds `build\SelfRadio.asi` and copies it into `dist\mods`. Everything it needs is in `third_party`.

## Credits

- [miniaudio](https://miniaud.io) by David Reid, public domain / MIT-0, for playing the songs
- [ViceHook](third_party/vicehook) SDK, MIT, see its `LICENSE` and `NOTICE.md`
- [Barlow Condensed](https://fonts.google.com/specimen/Barlow+Condensed) by Jeremy Tribby, SIL Open Font License (`dist/mods/SelfRadio/font-license.txt`)

Not affiliated with Rockstar Games or Take-Two. GTA VI and everything in it belongs to them.
