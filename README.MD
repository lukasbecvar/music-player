# Music Player
An offline music player: it reads a folder with music and offers it by song, album and artist, with playlists and a queue.
**Music files are never changed** and the app never connects to the internet.
C++20 · custom UI on SDL3 · FFmpeg · SQLite. One binary for Linux (x86-64, ARM64) and Windows.

## Preview
![preview](.github/assets/preview.png)

## Build
The host only needs Docker. Everything else is in the compiler image (`Dockerfile`).
```sh
./build.sh            # native Linux binary for this machine -> dist/music-player
./start.sh            # runs it (builds it first if it is missing)
./build.sh test       # unit tests
./test.sh -tc="*gapless*"   # some of them (doctest options)
./clean.sh            # removes build/ and dist/   (--image also removes the compiler images)
```
The first build creates the compiler image, which takes a few minutes.
By default the build limits CPU and memory so the machine stays usable: `JOBS=2 CPUS=1.5 MEM=4g`.
On an idle machine: `JOBS=8 CPUS=8 MEM=8g ./build.sh`.
Packages: `./build.sh appimage | deb | rpm | windows | release`. The Windows tools are in a separate `windows` image.

## GitHub Actions
- **CI** (`.github/workflows/ci.yml`): unit tests and a native build on every push and pull request.
- **Release** (`.github/workflows/release.yml`): when a GitHub release is published, separate jobs build and attach:
  | file | for |
  |---|---|
  | `music-player-<ver>-linux-x86_64`, `…-aarch64` | the plain Linux binary |
  | `MusicPlayer-<ver>-x86_64.AppImage`, `…-aarch64.AppImage` | any distribution |
  | `music-player_<ver>_amd64.deb`, `…_arm64.deb` | Debian / Ubuntu |
  | `music-player-<ver>-1.x86_64.rpm`, `….aarch64.rpm` | Fedora / openSUSE / RHEL |
  | `MusicPlayer-<ver>-windows-x64.exe` | Windows on x86-64 (single file) |
  | `SHA256SUMS` | checksums |
  The Linux files are built for x86-64 and 64-bit ARM, each on a machine of its own kind.
  The version comes from the tag (`v1.2.0` → `1.2.0`). The Linux files need glibc 2.35+ (Debian 12, Ubuntu 22.04, Fedora 36 and newer).

## Features
- **Formats:** MP3, FLAC, M4A (AAC, ALAC), OGG, Opus, WAV, AIFF, WMA, APE and WavPack.
- **Library:** the folder is read in the background and songs appear as they are found. Later starts read only new and changed files. A moved or renamed file keeps its place in playlists, a missing one stays there greyed out. When the disk is not connected the library stays and offers Try again.
- **Views:** all songs, albums with covers, artists, playlists and the queue. Songs sort by title, artist, album, year, date added, length and file name; every view remembers its sorting. Czech alphabet order, natural numbers.
- **Search:** in songs, albums, artists or the open playlist, without regard to case and diacritics.
- **Playlists:** right-click songs, a selection or an album, or drag them onto a playlist in the sidebar. Order by dragging. Export and import of M3U8.
- **Queue:** playing a song queues the whole list it is in, as shown. Play next, Add to queue, shuffle, repeat all or one, order by dragging. The list scrolls along with the playing song, except in shuffle. The queue is restored after a restart, paused.
- **Sound:** no gap between songs, ReplayGain by song or album (or off), follows the default sound device. A damaged file is skipped with a message; after five in a row the player stops.
- **Desktop:** media keys and the system's player controls through MPRIS on Linux. A second start brings the running window forward.
- **Quiet:** the window is drawn only when something changes.

## Keys
| | |
|---|---|
| Space | play or pause |
| ← → | jump 5 seconds |
| Ctrl + ← → | previous, next song (previous restarts the song after 3 seconds) |
| Ctrl + ↑ ↓, M | volume, mute |
| Ctrl + F | search |
| ↑ ↓, Enter | choose and play a song |
| Ctrl + A, Ctrl / Shift + click | selection |
| Delete | remove from the playlist or queue (never from the disk) |
| Alt + ← → | back, forward |
| F5 | look for changes in the folder |
| Ctrl + Q | quit |

## Files
| | Linux | Windows |
|---|---|---|
| library, playlists, log | `~/.local/share/music-player` | `%APPDATA%\music-player` |
| settings | `~/.config/music-player/settings.json` | `%APPDATA%\music-player` |
| covers (may be deleted) | `~/.cache/music-player/covers` | `%LOCALAPPDATA%\music-player\cache` |

## Command line
`--data-dir DIR` keeps everything in one folder, `--music DIR` sets the music folder, `--size WxH`, `--version`, `MP_DEBUG=1` for a verbose log.

`--automate FILE` drives the app from a file, one step per line: `click X Y`, `dblclick`, `rclick`, `move`, `drag X Y X2 Y2`, `wheel N`,
`key ctrl+F`, `mods shift+` (held until `mods none`), `text …`, `wait MS`, `shot FILE.png`, `quit`. Without a window and without sound:
`SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy SDL_RENDER_DRIVER=software`.

## Third-party components
| Component | Version | License | Where |
|---|---|---|---|
| SDL | 3.4.22 | zlib | window, input, rendering, sound, file dialogs (compiler image) |
| FFmpeg | 8.1.4 | LGPL-2.1-or-later | decoding, tags, resampling; only audio parts are built (compiler image) |
| SQLite | 3.55.0 | public domain | database (compiler image) |
| stb_image, stb_image_write, stb_truetype, stb_rect_pack | latest | public domain / MIT | images, fonts (`third_party/stb`) |
| NanoSVG | latest | zlib | icons (`third_party/nanosvg`) |
| nlohmann/json | 3.12.0 | MIT | settings (`third_party/nlohmann`) |
| doctest | 2.5.3 | MIT | unit tests only (`third_party/doctest`) |
| Inter | 4.1 | SIL Open Font License 1.1 (`assets/fonts/OFL.txt`) | UI font |

What the author's collection looks like and which rules came from it: [docs/music-survey.md](docs/music-survey.md).

## License
Music Player is released under the [MIT License](LICENSE).
