# Everplay — developer guide

How Everplay is built, packaged and released, and how each part works inside. For what the app does and
how to get it, see the [README](../README.md).

C++20 · Qt 6.8+ (Qt Quick / QML, Qt Multimedia, Qt WebSockets, Qt DBus on Linux) · TagLib 2 · CMake

**Formerly Nokturn.** An installed Nokturn updates itself to Everplay: the Windows setup moves it to the
new folder, Start menu entry and taskbar pin, and the first start moves the data (`…/Nokturn/Nokturn` →
`…/Everplay/Everplay`), so the library, sign-ins and settings stay. `nokturn://` links still open the app, and
plugins that `import Nokturn` are switched over on load. The server keeps its former name (`nokturn_server`)
and answers at `everplay.404piwko.wtf` as well as the former `nokturn.404piwko.wtf`, so the versions from before
the rename keep working; the app keeps its sign-in and shared playlists across the change of address.

## Building (Windows, MSYS2 UCRT64)

Required packages:

```bash
pacman -S mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,qt6-base,qt6-declarative,qt6-multimedia,qt6-websockets,taglib}
```

```powershell
.\build.ps1 -Run       # build + run
.\build.ps1 -Deploy    # standalone dist\ folder (works without MSYS2)
```

## Installer and updates

```powershell
.\build-installer.ps1                                       # installer\Everplay-<version>-setup.exe and -win64.tar.zst
.\release.ps1 -Version 0.3.0 -Notes "- What has changed"   # a new version for users
```

The installer is our own (`packaging/windows/setup/setup.cpp`, Win32 + Direct2D in the app's colors, under 1 MB).
`build-installer.ps1` packs `dist\` (with Deno) into `Everplay-<version>-win64.tar.zst` and builds the setup with
that file's size and SHA-256 inside; the setup downloads it from the same GitHub release, checks it and installs
per user to `%LOCALAPPDATA%\Programs\Everplay` (no admin rights). It takes over an install made by the old Inno
Setup installer, removes files the previous version had and this one doesn't, and copies itself as
`uninstall.exe` for *Settings → Apps*. Switches: `/SILENT` (progress window only), `/VERYSILENT`, `/DIR="…"`; for
testing `--payload <file>`, `--url <url>`, `--test` (separate registry entry and shortcuts), `--no-launch` and
`--preview <screen> <file.png>` (renders a screen without opening the window).

`release.ps1` bumps the number in `CMakeLists.txt`, builds the setup and the package, computes SHA-256, commits,
tags `v0.3.0`, pushes and creates a **GitHub Release** with both (requires `gh` and a public repository). Without
`-Notes` the change list is generated from the commits.

Publishing the release starts the **Linux AppImage** workflow (`.github/workflows/linux-appimage.yml`, GitHub
Actions on Ubuntu 22.04 with Qt 6.8 and TagLib 2): it builds `Everplay-<version>-x86_64.AppImage` with Deno
inside, checks that it starts and attaches it with its `.sha256` to the same release a few minutes later.
It can also be run by hand from the Actions tab (without a tag it only builds an artifact).
The **Windows installer** workflow (`.github/workflows/windows-installer.yml`, MSYS2 UCRT64 on GitHub Actions) does
the same for the setup and its package, so a release can also be made without Windows: bump the version in
`CMakeLists.txt` on `main`, then `gh release create vX.Y.Z --target main --generate-notes`.

The app (`src/Updater.*`) checks `releases/latest` 5 s after startup and every 6 hours. When the release is newer,
it shows a dialog with the change list: *Update now* downloads the installer, verifies SHA-256 (the `digest` field
from the API or the `.sha256` file), runs it with `/SILENT` and closes Everplay — the setup downloads the new version, replaces
the previous one and starts it. *Skip this version* silences the dialog until the next release; manually:
*Settings → Check for updates*. On Linux the AppImage downloads the new `…-x86_64.AppImage` next to itself
(SHA-256 verified), renames it over the running file and restarts; a build installed from source opens the release
page instead. `EVERPLAY_UPDATE_API=<url>` overrides
the API URL (testing).

## Languages

The source language is **English**: user-visible text in QML goes through `qsTr()`, in C++ through `tr()`.
Translations live in `i18n/` as JSON (embedded in the app as a resource):

- `i18n/pl.json` — English text → Polish. Plural strings (`"%n tracks"`) map to an array of Polish forms
  `[one, few, many]`, e.g. `["%n utwór", "%n utwory", "%n utworów"]`.
- `i18n/en.json` — only the English plural forms `[one, other]`.

The language is picked in *Settings → Appearance → Language* (and on the first wizard screen): *System* follows
the operating system (Polish system → Polish, otherwise English). Switching takes effect immediately.

```bash
python scripts/check_translations.py           # missing / unused translations, Polish text left in sources
python scripts/check_translations.py --strict  # exit code 1 when something is missing (for CI)
```

Adding a language: create `i18n/<code>.json` (same keys as `pl.json`), add it to `qt_add_resources` in
`CMakeLists.txt`, add the plural rule in `JsonTranslator::pluralIndex` (`src/Language.cpp`) and the option in
the language switch (`qml/pages/SettingsPage.qml`).

## System integration

- **Windows — System Media Transport Controls:** Everplay shows up in the system media flyout (next to the volume
  control, in Quick Settings, on the lock screen) with the title, artist, album, cover and timeline. The Play /
  Pause / Next / Previous / Stop buttons and seeking from the system control the player. **Media keys** on the
  keyboard go to the active SMTC session, so they also work with the window minimized. If SMTC is unavailable,
  the keys are registered as global hotkeys (`RegisterHotKey`). The implementation uses the WinRT ABI directly
  (`src/platform/WinRtMedia.h`), so it works with MinGW without C++/WinRT; only the system `runtimeobject`,
  `shlwapi` and `shcore` libraries are linked.
- **Linux — MPRIS:** the same over D-Bus (GNOME/KDE panel, media keys, `playerctl`).

## Building (Linux)

Required: Qt **6.8+** (base, declarative, multimedia with the FFmpeg backend, websockets, dbus modules),
TagLib **2**, CMake, Ninja, a C++20 compiler.

```bash
# Arch / Manjaro
sudo pacman -S cmake ninja qt6-base qt6-declarative qt6-multimedia qt6-multimedia-ffmpeg qt6-websockets taglib
# Fedora 41+
sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtmultimedia-devel qt6-qtwebsockets-devel taglib-devel
# Debian 13 / Ubuntu 25.04+ (older releases have Qt < 6.8 or TagLib 1 — use Qt from the qt.io installer / aqtinstall)
sudo apt install cmake ninja-build g++ qt6-base-dev qt6-declarative-dev qt6-multimedia-dev qt6-websockets-dev libtag-dev
```

```bash
./build.sh --run        # build + run
./build.sh --install    # install into ~/.local (the "everplay" program, icon, .desktop file) — PREFIX=… changes the location
./build.sh --appimage   # standalone Everplay-x86_64.AppImage (downloads linuxdeploy)
QT_DIR=~/Qt/6.8.3/gcc_64 ./build.sh   # Qt outside the system
```

On Linux:
- the program is called `everplay`, data and settings are in `~/.local/share/Everplay/Everplay/`;
- **MPRIS** — media keys, GNOME/KDE panel controls and `playerctl` work right away;
- **signing in to YouTube Music** uses Chrome / Chromium / Brave / Edge / Vivaldi from PATH (Snap versions only as
  a fallback — Snap's sandbox doesn't allow a profile in a hidden directory). You have to close the sign-in window
  yourself after signing in (on Wayland another app's window title can't be read);
- **cookies** are encrypted with a key from the system password store (GNOME Keyring / KWallet via `secret-tool`,
  the `libsecret-tools` / `libsecret` package); without it the file is plain text, but with `0600` permissions;
- **yt-dlp** is downloaded as the standalone `yt-dlp_linux` (or `_aarch64`) file, also with SHA-256 verification;
- **CrispASR** (lyric timing) is downloaded from the settings like on Windows (the `linux-x86_64-vulkan` package,
  `linux-x86_64` without the Vulkan loader); on other architectures Everplay looks for the `crispasr` command.

Developer tool: `Everplay.exe --tour <folder>` (Linux: `everplay --tour <folder>`) walks through every screen and
saves PNG screenshots of them.

## First run

On first start Everplay shows a wizard (it can be skipped and started again in *Settings → Appearance*):

1. **Welcome** — including the interface language.
2. **Layout** — full / compact sidebar and the "Now playing" panel visible / hidden. Each variant has an animated
   window thumbnail (moving highlight, a playing track, the visualizer), and the choice changes the app right away.
3. **Colors** — accent from the cover (the thumbnail cycles through "covers") or fixed; live or calm background.
4. **Music** — folders with scan progress, signing in to YouTube Music (account, number of liked songs and
   playlists) and downloading the yt-dlp playback engine.
5. **Playback** — crossfade with a preview of the tracks overlapping, transition style, smart transitions,
   lyric timing (alpha, depending on the hardware).
6. **Integrations** — Discord status (with the application ID) and controls (shortcuts, MPRIS on Linux).
7. **Summary** of the choices.

Appearance and layout settings (`[ui]` in `settings.ini`) are remembered between launches.

## Local files — how it works

- **Folders** are chosen in *Sources → Local files → Add folder* (or from the Library). On the first run the
  system *Music* folder is added. The scan includes subfolders.
- **Formats:** MP3, FLAC, M4A/AAC/ALAC, OGG, Opus, WAV, WMA, AIFF, APE, WavPack, MPC.
- **Tags** (title, artist, album artist, album, year, number, genre, duration, quality) are read by TagLib.
  No tags → the file name and the folder name.
- **Covers:** embedded in the file or `cover/folder/front.jpg|png` in the album folder. They're cropped to a square
  and saved in the cache; the interface accent color is computed from the cover.
- **Cache:** `%APPDATA%\Everplay\Everplay\library.json` + `covers\`. Later scans are incremental — unchanged files
  (size + modification date) aren't read again. A scan starts in the background on every launch.
- **Queue:** clicking a track in a list (album, playlist, search results) makes that list the queue.
  Volume, shuffle/repeat modes and the last track and position are remembered.
- The `EVERPLAY_PROFILE=<directory>` variable moves the settings and cache elsewhere (handy for testing).

## YouTube Music — how it works

- **Signing in (two stages):** *Sources → YouTube Music → Sign in with the browser*.
  1. Everplay starts the installed Chrome / Edge / Brave as a separate window with its **own clean profile**
     (`%APPDATA%\Everplay\Everplay\browser`) — **without** DevTools, because Google blocks signing in in browsers
     with remote debugging ("This browser or app may not be secure"). You sign in as usual.
  2. When the window shows YouTube Music, Everplay closes it and starts the same profile invisibly (headless)
     with the DevTools Protocol only to read the session (`Storage.getCookies`, `SAPISID` + `LOGIN_INFO` required).

  Your regular browser profiles aren't touched. As a fallback you can paste the `Cookie` header manually.
- **Storage:** the cookies (youtube.com domains only) are encrypted with DPAPI in `youtube.cookies` — only your
  Windows account can read them. *Sign out* removes them together with the browser profile.
- **API:** YouTube Music's internal API (InnerTube, the `WEB_REMIX` client) with the `SAPISIDHASH` header — just
  like the website: account, liked songs (`VLLM`), library playlists, playlist contents (with further pages),
  search. The content language follows the interface language. The heart in Everplay likes / unlikes the track
  on the account too.
- **Artist profiles:** click an artist name anywhere (track lists, player bar, "Now playing", full screen) or an
  artist in the Library. The page shows the YouTube Music profile — photo, description, subscribers, popular songs,
  albums, singles, playlists and related artists (sections named as YouTube Music names them) — plus the artist's
  tracks from your library. Artists of local files are looked up on YouTube Music by name. Albums and playlists
  opened from a profile are loaded on demand and don't become part of the library. YouTube Music shows only the
  first ten singles / albums of a section; *Show all* next to it loads the whole list (up to 500), and *Show all*
  next to *Popular* opens the artist's song list (YouTube Music itself keeps at most 150 there).
  The artist of a SoundCloud track opens the uploader's **SoundCloud profile** instead: photo, description,
  followers, the owner's links and tabs — an overview (popular tracks, newest uploads, albums, playlists, similar
  artists), all tracks, albums, playlists, likes, reposts and followed profiles, loaded 50 at a time
  (`SoundCloudService::loadProfilePart`). ▶ on a playlist's card plays it without opening it. Your own profile is
  under *My profile* on the Sources page. Profiles also come up in search — all of them with the *SoundCloud*
  filter, and under *All* the ones whose name is exactly what was typed. A pasted soundcloud.com link to a profile,
  playlist or track finds just that.
  (`--tour <dir> --tour-sc-profile "<query>"` searches, opens the first profile, its tabs and a playlist, and plays from it.)
- **Playback:** the audio stream URL comes from **yt-dlp** (the *Download* button fetches the official release
  from GitHub and verifies SHA-256; on Windows the faster unpacked build `yt-dlp_win.zip`). A newer release is
  installed by itself: GitHub's latest tag is compared with `yt-dlp --version` at start and every 6 hours (at most
  once a day once they match, `youtube/engineCheckedAt`); on Windows the old folder is moved aside first, which
  fails cleanly while it runs, and the next round tries again. A yt-dlp call is ended after 45 s, so a hung one
  fails the track instead of loading for ever. URLs are cached until
  they expire; the next track in the queue (also with shuffle) and a track you hover over are prepared in advance.
  yt-dlp needs a JavaScript runtime — the Windows installer ships **Deno**; otherwise Everplay uses Deno or
  Node.js if present. URLs are resolved **anonymously first** (~2 s); the account cookies are only a fallback
  (age-restricted tracks, bot checks), because with them yt-dlp needs ~5 s per track.
  If a stream URL can't be opened, Everplay asks for a fresh one once (through the account when signed in)
  before skipping the track. `EVERPLAY_STREAM_DEBUG=1` prints how long each yt-dlp call took.
- **Note:** this is an unofficial way of using YouTube Music and goes against YouTube's terms of service. Changes
  on YouTube's side can break it (then *Update* next to yt-dlp helps), and in the extreme case they may lead to
  account restrictions.

## Spotify — how it works

- **What it does:** syncs your Spotify playlists (your own and followed ones) and liked songs into Everplay. They
  show up in the sidebar ("Liked on Spotify" + one entry per playlist) and in the library.
- **Artist pages:** while signed in, the artist of a Spotify track opens their Spotify page — photo, followers,
  genres, popular tracks, albums and singles (Web API `/artists`, `/top-tracks`, `/albums`); an album opens with
  its tracks. They play through YouTube Music like every Spotify track and don't join the library. *On YouTube
  Music* leads to the same artist there. Signed out, the artist is looked up on YouTube Music as before. Tracks
  synced before this version get the artist link at the next sync.
  (`--tour <dir> --tour-spotify-artist` signs in from the browser profile, syncs and opens an artist.)
- **Playback:** Spotify doesn't let third-party apps stream its audio, so each Spotify track is matched to
  YouTube Music when you play it (search "artist title", then the best match by title, artist and duration) and
  played through the same yt-dlp path as YouTube tracks. Matches are cached in `spotify-matches.json`; a track
  with no match is skipped with a notice. This needs the yt-dlp engine (see above), not a YouTube account.
- **Sign-in with the browser (default, a free account is enough):** *Sources → Spotify → Sign in with the
  browser*. Like for YouTube, Everplay opens Chrome / Edge / Brave as a separate window with its own clean profile
  (`%APPDATA%\Everplay\Everplay\browser-spotify`) and no DevTools; you sign in to Spotify as usual. When the web
  player appears, the window closes, and the same profile is started invisibly (headless, DevTools Protocol) on
  `open.spotify.com` to pick up the access token the web player gets for itself. The public Web API rate-limits
  that token ("API rate limit exceeded"), so the library is read with the web player's own GraphQL queries
  (`profileAttributes`, `libraryV3`, `fetchPlaylist`, `fetchLibraryTracks` on `api-partner.spotify.com`):
  their names, hashes and headers are taken from the web player's requests, and the ones it doesn't send while
  we watch (liked songs come from its local cache) are looked up in its JavaScript. The token lasts about an hour
  and is renewed the same invisible way (~15 s) when needed; it's kept encrypted in `spotify.token` until it
  expires. *Sign out* removes it together with the browser profile. This is an unofficial way of using Spotify
  (like the YouTube Music integration) — changes on Spotify's side can break it.
- **Your own Spotify app (optional):** since February 2026 Spotify's developer mode needs **Premium**. With
  Premium you can use an official app instead (*Use my own Spotify app*):
  1. Open <https://developer.spotify.com/dashboard> and create an app.
  2. Add the redirect URI `http://127.0.0.1:43117/callback` and tick **Web API**.
  3. Copy the app's **Client ID** into *Sources → Spotify* and click *Sign in to Spotify*.

  This uses OAuth 2.0 Authorization Code with PKCE (no client secret) in your regular browser; Everplay listens on
  `127.0.0.1:43117` for the redirect. Read-only scopes: `playlist-read-private playlist-read-collaborative
  user-library-read`. The refresh token is encrypted (DPAPI / Secret Service) in `spotify.token`. A build can ship
  a built-in ID: `-DEVERPLAY_SPOTIFY_CLIENT_ID=<id>` in CMake.
- **Sync:** a few seconds after start and with the refresh button; the data is cached in `spotify.json`. With your
  own app, playlists whose `snapshot_id` didn't change aren't downloaded again.
- **Covers:** Spotify serves playlist covers as WebP — the build needs the Qt image formats plugins
  (MSYS2: `mingw-w64-ucrt-x86_64-qt6-imageformats`; the Linux AppImage gets them from `qtimageformats`).

## FLAC from open sources — how it works

- **Turning it on:** *Sources → Open FLAC sources* (off by default), with a switch for each of the two sources.
  Search then gets a *FLAC* filter and a *FLAC from open sources* section under *All*: albums and concerts as
  cards, then single files. Nothing needs an account or a key.
- **Only music that may be shared:** Everplay doesn't look for "any FLAC on the internet".
  - **Internet Archive** (`archive.org/advancedsearch.php`, then `archive.org/metadata/<item>` for the files):
    items with FLAC files from the Live Music Archive (concerts taped with the bands' permission), netlabel
    releases, and community uploads (`opensource_audio`, `audio_music`) that state a Creative Commons or
    public-domain licence. Other community uploads are left out — anyone can upload there, licensed or not.
    The query looks at the items' title, creator and subject, sorted by downloads; when few items match, their
    descriptions (a concert's setlist) are searched too, so a song can be found by its title. The first five
    items' files become tracks: all of them when the artist or album matches, otherwise only the files named
    like the query.
  - **Wikimedia Commons** (`commons.wikimedia.org/w/api.php`, search with `filemime:audio/x-flac`): freely licensed
    and public-domain recordings, much of it classical. "Composer - Piece (Performer, year)" names are split into
    an artist and a title.
- **Playing:** straight from the file ("ia:<item>/<file>", "wc:<file>" go through `StreamResolver` like
  SoundCloud's ids). Internet Archive files stream from their URL; Wikimedia's servers answer *429 Too Many
  Requests* to a player that keeps reconnecting to a big file (every seek), so those files come in one request into
  memory (`StreamFetch`, up to 320 MB) and play while they arrive — a seek past what has arrived waits for it.
- **The licence:** each track's ⋯ menu shows it (*Licence: CC BY-NC-SA 3.0*, *Public domain*, *Shared with the
  band's permission*) and opens the file's page at the source; an album's page shows it under the title.
- **Saving:** *Save the FLAC file to your library* in the ⋯ menu, or *Save FLAC (1.1 GB)* on an album's page. Files
  go to `Music/Everplay FLAC/<artist>/<album>/<nn title>.flac` (the folder can be changed on the card in Sources),
  one at a time; tags the file is missing (Wikimedia files often have none) are written from the source's data,
  with the licence and the page's address. The folder joins the library's folders and is scanned, so the files
  turn into local tracks.
- **Liked** open-source tracks are kept in `open-music.json` and show up in *Liked* and the library; they don't
  go to the Everplay account (the server shares YouTube Music and SoundCloud tracks only).
- **The browser version** has the same switch (*More*), searches both sources from the browser and plays the files
  directly; the ⋯ menu shows the licence, downloads the file and opens its page. Its CSP allows `archive.org`
  and `commons.wikimedia.org` for that.
- `--tour <dir> --tour-flac "<query>"` turns it on, searches, plays and seeks, opens the first album and saves its
  shortest file into the library.

## Start-up — how the window appears at once

The window is on screen ~0.1 s after Everplay starts, filled with its background; the interface slides into it
by ~0.5 s. Before, nothing showed until all of it was built and drawn (~0.65 s, more on a cold start).

- **The window first, the interface after:** `Main.qml` is only the window. Its colour is the one it had last
  time (`Theme` saves it as `ui/windowColor`), since the theme isn't made yet. The interface is `Shell.qml`; its
  files compile on a thread of their own from the start, and it's built once the window's first frame is on
  screen, then arrives with its usual intro (panels one after another, the backdrop fading in).
- **Windows: no GPU check before the window:** Qt's Windows plugin asks Direct3D 9 which GPU drives the main
  display when the first `Qt::Window` is made (a workaround for an old AMD driver bug, QTBUG-50371), which held
  the window back ~140 ms. The window is made as a dialog, which skips it — to Windows the same frameless
  window — and becomes a plain window right after (`main.cpp`).
- **Windows: the GPU device in parallel** (`src/platform/EarlyGraphics.*`): making the Direct3D 11 device loads the
  GPU driver (~150–200 ms), and Qt makes it only when the window is first exposed. Everplay makes it on its
  own thread as `main()` begins, and the window adopts it (`QQuickWindow::setGraphicsDevice`); after a GPU
  reset the window makes its own again. Until its first frame, the window is filled with its colour through
  GDI, so it isn't see-through. While the device is still being made, the services (`Theme` → `Player`,
  `Library`, `Plugins`…) are made, so the interface needs less after the first frame.
- `EVERPLAY_PERF_DEBUG=1` logs when the window was shown, when its first frame was drawn and when the interface
  was built, in ms after start.

## Motion and frame rate

- **Frame rate:** Qt Quick draws in step with the screen's refresh, so on a 144/165 Hz monitor animations run at
  that rate (`EVERPLAY_FPS_DEBUG=1` prints the frames drawn each second and the screen's refresh rate).
- **Syncing doesn't stall the interface:** YouTube Music and SoundCloud answers (up to a few MB of JSON per page
  of a liked list) are parsed on worker threads, and so is walking a page for its tracks; the GUI thread only
  stores the results. A sync of a few thousand liked tracks used to take the frame rate down to ~60 fps for most
  of its ~15 s; now only the library's refresh at its end shows (~0.1 s). `EVERPLAY_PERF_DEBUG=1` logs when the
  GUI thread was blocked, the model rebuilds and the YouTube sync's start and end.
- **Motion blur** (*Settings → Appearance*, on by default): while a page slides in or a page's list scrolls, the
  pages are drawn through `MotionBlur` — the picture averaged along the way it moved during the frame (16 samples,
  a 360° shutter, at most 56 px). Only while something moves; a still page stays sharp. The shader is
  `qml/shaders/motionblur.frag`, compiled with `qsb --qt6 --msl 12 -o motionblur.frag.qsb motionblur.frag` and kept
  compiled in the repository, so builds don't need Qt Shader Tools; if a platform can't load it, the effect stays
  off. `--tour <dir> --tour-blur` takes pictures mid-motion.

## Where things come from

Wherever sources mix, a badge says where something is from (YouTube Music, SoundCloud, Spotify, the Internet
Archive, Wikimedia Commons, yours): the
playlists found by search (a pill on each card, and before the second line in the side column), the home page's
radios and playlists, and an icon after the title in the home page's narrow track grids (the wide lists have a
source column). Artist pages carry the badge in their header, and albums and playlists opened from them say it
in their label (*ALBUM · YOUTUBE MUSIC*, *ALBUM · SPOTIFY*). `--tour <dir> --tour-sources "<query>"` shows them.

## Discovering new music — how it works

- **Track radio:** *Start radio* in a track's ⋯ menu, or the radio button in the player bar for what plays. The
  track plays on (or starts) and similar songs follow: YouTube Music's radio of it, SoundCloud's related tracks for a
  SoundCloud track, and for local files and Spotify tracks the radio of the same song found on YouTube Music. Songs
  heard in the last three days go to the end, and the same artist comes again only after three others. Near the
  end of the queue the radio of the track playing is added, so it doesn't run out (`Radio`, context `radio:<id>`).
- **When the queue ends** (*Keep playing* in Settings), a radio of the last track plays instead of the library. It
  is prepared while that track plays; offline it falls back to the next playlist or the library as before.
- **Recommended for you:** eight YouTube Music radios per refresh — five from the artists that say the most about
  the taste (what is listened to, liked, saved) and three from anywhere else in it, so the picks don't only follow
  the favourites. Everything already in the library or heard is left out. A pick offered two days ago and still
  not played makes room for others (it may come back after a month). The picks are made again every 4 hours and
  after 12 tracks listened to.
- **Home page:** *Radios for you* (a radio of a track for each artist listened to most lately, drawn anew with
  each refresh), *Recommended for you* (picks by artists you know) and *New artists for you* (picks by artists
  with nothing in the library or history). `--tour <dir> --tour-discover "<query>;<soundcloud query>"` tries the
  radios, autoplay and the home page.
- **The browser version** has *Start radio* in the track menu too (YouTube Music tracks); its queue already goes on
  with radios.

## Year in music — how it works

- **When:** from **4 December** until the end of January, a notification (`qml/components/WrappedPrompt.qml`)
  says the year's recap is ready — once the year has at least 10 plays. Opening or closing it keeps it from
  showing again (`wrapped/seen` in `settings.ini`); the recap stays on *Stats* as a banner for the same
  weeks, and `ListeningHistory::wrappedYear()` says which year it is (January shows the year before).
  `EVERPLAY_WRAPPED_DATE=<yyyy-MM-dd>` pretends it is another day.
- **What it shows** (`qml/pages/WrappedPage.qml`, a story of full-colour slides — click, → / ←, Esc): the
  minutes and plays, the top artist and the top five artists, the top track and the top five tracks, genres,
  the part of the day with the most listening and an hour-by-hour chart, the months, the longest streak and the
  busiest day, and — when more than one device played — a slide that says they were put together.
- **Several devices, one story:** `ListeningHistory::wrapped(year)` takes what was heard here and the account's
  plays from every device (`GET /library/plays?from=<ms>&to=<ms>`, fetched when the recap opens and once a
  few seconds after the start while it is pending: `OnlineService::fetchWrapped`). A play both lists hold —
  the server sends this device's back — is counted once (same track key and start time). Offline, or without an
  account, the recap is made of this device alone. The *Stats* page is unchanged: it counts only what was
  heard on the device it is opened on.
- `--tour <dir> --tour-wrapped` prints the numbers and takes a picture of every slide.

## Mixing tracks — how it works

- **Where:** the **Mix** button on a playlist, album or artist page (like in Spotify) — settings are separate for
  each playlist: transition style and length (2–16 s). The global **crossfade** for other queues is in
  *Settings → Playback* (0 = off). A playlist's Mix takes precedence over the crossfade.
- **Transition styles:**
  - *Crossfade* — classic, constant power (sin/cos);
  - *Rise* — a high-pass filter gradually cuts the lows of the ending track, the next one comes in later;
  - *Bass swap* — the highs crossfade over the whole transition while the bass switches quickly halfway (like a
    DJ: never two kick drums at once);
  - *Echo* — the ending track fades away into an echo (375 ms) from which the next one emerges;
  - *Automatic* — an energetic ending gets a bass swap, a calm one a crossfade.
- **Smart transitions** (on by default): silence at the end of the recording (< −50 dBFS for 0.8 s) starts the
  next track right away, a fade-out recorded in the track (≥ 14 dB below the average for 1 s) starts the
  transition earlier, and silence at the start of the next track (up to 4 s) is skipped.
- **How:** the player has two "decks" (two `QMediaPlayer`s). The next track is loaded on the second deck a dozen
  or so seconds before the end (YouTube stream URL included), and during the transition the samples of both decks
  are summed by `AudioEngine` — before the equalizer, so the equalizer, limiter and visualizer work on what you
  hear. The envelope starts only when the first samples of the new track arrive, so a delayed start leaves no gap.
  Seeking, "next" or pause during a transition are handled (the transition ends at once).
- The sound never waits for the GUI thread: the decoders' samples are mixed and equalized on the decoders' own
  threads (connected directly), and the audio sink pulls from the ring buffer (~200 ms cushion) on a thread of its
  own — dragging the window's edge, which re-lays the interface out for every step, used to cut the sound.
  The sink follows the system's default output device (headphones plugged in, the default changed in Windows'
  settings) and is opened again when its device fails; the decks' muted clock outputs move with it, since a
  clock left on a vanished device stops the playback. The UI
  still stays light: search results, artist songs and opened collections are appended to the track model instead
  of rebuilding it, and lists create their rows' hover-only controls and cover motifs on demand. The playback
  position (lyrics, progress bar) is corrected by what still waits in the buffers.
- Diagnostics: `EVERPLAY_AUDIO_DEBUG=1` prints the sample rate and the number of buffer underruns every 3 s;
  `EVERPLAY_PERF_DEBUG=1` reports every GUI thread stall over 60 ms and how long model rebuilds take
  (`Everplay.exe --tour <dir> --tour-perf` plays a track while searching and opening artists;
  `--tour-resize "<query>"` plays one while the window's width changes every frame and the GUI thread stalls).

## Lights and TV — how it works

- **Effects from the music** (`src/platform/Lighting.*`, *Settings → Lights and TV*), 60 frames a second from
  the player's spectrum and the cover's colours. A beat is the bass level rising fast against its own recent past
  and the recent strongest rises, at least half a beat after the last one; the tempo is the median of the last
  eight gaps. The level is the player's own (`PlayerController::bassEnvelope`: the played samples through two
  low-passes at 120 Hz, linear): the spectrum bars are in dB and clip at full scale, where loud, distorted kicks
  sit, so nothing rises there. If no kick is found in loud music the beats go on at the known tempo for up to 64
  beats. A build-up is the bass gone while the rest goes on (a snare roll, a riser, a breakdown) and
  rises over about four seconds; a drop is a hard kick after a build-up or a stretch with little bass.
  One colour for a whole device: *Kick pulse* (a new colour on every kick, black between), *Strobe*, *Blinders*
  (warm white on the one of every bar), *Rave*, *Spectrum*, *Cover*. Each LED by its place: *Chase* (segments
  stepping on the quarter beats), *Wave*, *Lasers*, *Spin*, *Ripples*, *Left / right*, *Pyro* (flames flaring on the
  kick), *Rain* (drops falling faster with the hi-hats), *UV* (violet with white specks), *Sparkles*, *Equalizer*.
  *Concert (auto)* changes the effect every 16 beats and on every drop. Over every effect but the calm ones (cover,
  spectrum, equalizer) a build-up brings faster and faster flashes and black in the gap before the drop, and the
  drop a white blast. *Strobe flashes* (off by default, with a warning about photosensitive epilepsy) makes those
  hard: white on the beat, twelve a second through a drop.
  With nothing playing, the cover's colour dimmed.
- **Latency:** the spectrum comes from the samples the sound card has just taken, so it is ahead of the speakers by
  what the card holds (up to 80 ms). Each frame is drawn at once and sent when the card lets that music out
  (`PlayerController::outputLatency`), plus *Timing* (−200 to +300 ms) for the rest of the chain. Nothing queues
  up: OpenRGB gets a frame only onto an empty socket, Chroma one request per device at a time, the newest frame
  wins, and the sockets to OpenRGB and the TV send small packets at once (no Nagle).
- **OpenRGB** (openrgb.org) drives most RGB hardware — AIO coolers, motherboards, RAM, graphics cards, fans,
  keyboards, mice — through its SDK server (TCP 6742, protocol version 0: the controllers' descriptions give their
  LED counts, and a keyboard zone's key map the place of each LED — the LEDs of other zones go round a ring, which
  suits fans and pumps; each controller is put in its direct mode and gets its colours with `UPDATELEDS`). The vendors' own apps (iCUE,
  NZXT CAM, Armoury Crate) fight it over the devices and have to be closed. Another computer's OpenRGB works too
  (*OpenRGB address*). Lost connections are tried again every 5 s.
- **Razer Chroma** (Windows, with Synapse): a session with the Chroma SDK's REST server (`localhost:54235`),
  `CHROMA_STATIC` (one colour) or `CHROMA_CUSTOM` / `CHROMA_CUSTOM2` (the keyboard's 6 × 22 keys, the mouse's
  9 × 7 grid, the strips of the others) for the keyboard, mouse, mousepad, headset, keypad and Chroma Link about
  15 times a second, a
  heartbeat every 5 s; ending the session (turning it off, quitting) gives the lights back to Synapse.
- **The TV visualizer** (`src/platform/TvVisualizer.*`, the page in `src/platform/tv/index.html`): with it on,
  Everplay listens on port 47820 on every network interface. `/` is the page, `/cover` the cover of what plays
  (only that file), and a WebSocket on the same port gets the 48 bands, the loudness, the beat, the lighting colour,
  the cover's colours, the kick, the tempo, a build-up, a drop, the strobe setting and the track 60 times a second
  while a screen watches. Several screens show the same thing at the same moment: Everplay picks the look, keeps
  the looks' time, turn, colour and beat count, and stamps each frame with its own clock (`n`, ms) and the time
  until the sound card lets that music out (`w`, as the lights wait). A page finds the gap between the two clocks
  as the smallest `arrival − n` it has seen (creeping up slowly) and shows each frame at `n + gap + w + dl`, `dl`
  being that screen's own delay. A page says hello with an id of its own (one per tab, so two windows of one
  browser on two monitors are two screens), its browser and monitor; *Settings → Lights and TV* lists the
  screens, with *Show* (the name big on that screen) and the delay, kept per address and monitor
  (`tv/delay/…`). The page draws twelve
  looks — a ring, mirrored bars, a tunnel, a warp and a kaleidoscope on MilkDrop-style feedback (the last frame
  zoomed, turned and recoloured), a plasma, stage lasers, hyperspace, an LED wall (a new pattern every bar), moving
  heads, pyro, a laser tunnel — with sparks and rings on the beat, the picture doubling and shaking on a hard kick,
  faster and faster flashes through a build-up and black before the drop, and on the drop an explosion and the
  title across the screen; with the strobe allowed, white flashes on the hard beats and twelve a second through a
  drop. The look changes every 32 beats and on drops, or stays on the one picked in the settings; on a page A
  and Space / arrows do the same for every screen, S turns the strobe off on that screen only, F / OK / a click
  go full screen. The page lowers its resolution on a slow screen,
  and shows the title and cover for a while after the track changes. Anyone on the network can open it while
  it's on, so it's off by default; Windows asks once to let it through the firewall.

## Discord status

- *Settings → Discord*: a **"Listening"** status with the title, artist, cover (URL from YouTube Music; for local
  files the cover of the matched YouTube Music track) and a progress bar; for YouTube tracks — a "Listen on
  YouTube Music" button. When paused the status disappears (optionally it stays).
- Works through the Discord app's local IPC (Windows: `\\.\pipe\discord-ipc-N`, Linux: `discord-ipc-N`
  in `$XDG_RUNTIME_DIR`, also Discord from Flatpak/Snap and Vesktop). Nothing goes over the internet from Everplay.
- Discord requires an **application ID**: create an application at
  [discord.com/developers/applications](https://discord.com/developers/applications) (its name shows up as
  "Listening to <name>"), copy the *Application ID* and paste it in the settings. It can also be built in at
  compile time: `-DEVERPLAY_DISCORD_CLIENT_ID=…` (Linux: `DISCORD_CLIENT_ID=… ./build.sh`). When a track has no
  cover online the status shows the logo from the server (`/static/logo-512.png`).
- Older Discord clients that don't know the newer fields (status type, buttons) get the basic version.

## Playlists — how it works

- **New playlist:** the **+** next to *Playlists* in the sidebar, *New playlist…* in a track's menu (⋯ or right-click),
  or *Save as a new playlist…* in the ⋯ menu of any playlist, album or artist page (a copy with its tracks).
  The dialog asks where to save it:
  - **This computer** — kept in `playlists.json` in the data directory. It can hold any track: local files,
    YouTube Music and Spotify tracks. Their data is stored with the playlist, so search results stay playable.
  - **YouTube Music** (signed in) — created on the account (InnerTube `playlist/create`), private / unlisted /
    public; it shows up in YouTube Music on the phone too. Spotify tracks go in as their YouTube Music match,
    local files are skipped.
- **Adding and removing:** *Add to playlist* in the track menu lists your own playlists (local and YouTube Music);
  *Remove from this playlist* on the playlist's page. YouTube Music edits go through `browse/edit_playlist`
  (removing needs each entry's `setVideoId`, read from the playlist).
- **Playlist settings** (⋯ next to Play): rename / description, who can see it (YouTube Music), sort order
  (playlist order, reversed, title, artist, album, duration — remembered per playlist), save as a new playlist,
  delete (YouTube Music playlists are deleted on the account too — it asks for a second click). The cover and the
  Mix settings work as for any playlist.
- YouTube Music playlists you only saved (someone else's) can't be edited — YouTube Music refuses the change.

## Online features — how it works

Share links, shared playlists and listening rooms go through the Everplay server (`server/`, see
[Server](#server-vps)), by default `https://everplay.404piwko.wtf` (the same server also answers as `nokturn.404piwko.wtf`, the address of the former name). Nothing is sent there until one of these
features is used.

- **Account:** the first time you share something, Everplay makes an account with the name from
  *Settings → Online → Your name* and gets a token (kept encrypted like the other tokens, in
  `online-<server>.token`). Until it has a login it lives only on that device, so *Settings → Online → Everplay
  account* asks to **set a login and a password** (no e-mail): then it's an account to sign in to from any device
  — the desktop app, Android, the browser version. A **recovery key** (`XXXX-XXXX-XXXX-XXXX-XXXX`, shown once)
  sets a new password when the old one is forgotten; *New key* replaces it. Passwords and keys are kept as salted
  scrypt hashes; signing in is rate-limited per address and per login.
- **Signing in brings the device along:** a device that used Everplay on its own (an account with no login) and
  signs in to an account moves everything of it there — its shared playlists (owned and joined), likes,
  history and share links — so nothing is lost; a copy of the same YouTube Music / Spotify / SoundCloud playlist
  is kept once. A device signed in to another account only leaves it.
- **Devices:** the account lists its signed-in devices (named after the computer or phone) with when each was
  last used; any of them can be signed out from another one, and a new password signs out all the others.
  *Sign out* on a device keeps the account on the server. *Delete the online account* removes the name, the
  links and the shared playlists you own from the server.
- **What travels:** only YouTube Music and SoundCloud tracks, the sources everyone can play. A Spotify track goes
  as its YouTube Music match, a local file as the YouTube Music track that matches its artist, title and duration;
  a track without a match is skipped with a notice.
- **Share links:** *Copy a share link* in a track's menu (⋯ or right-click) or the share button on the player bar
  copies `…/t/<code>`. Opened in a browser, the page shows the track (with a preview in chat apps), an *Open in
  Everplay* button (`nokturn://t/<code>`, the scheme of the former name) and a *Listen on YouTube Music / SoundCloud* link; opened in Everplay, the
  track plays.
- **Shared playlists:** *New playlist → Save to: Shared*. The invite link (`…/p/<id>`) is copied right away and
  can be copied again from the playlist's ⋯ menu. Everyone who opens it joins: the playlist shows up in their
  sidebar, and what anyone adds or removes reaches the others at once (WebSocket). The owner renames and deletes
  it (for everyone); the others can leave. The owner can set a **password** (playlist ⋯ menu): others then enter it
  to join through the link, and the link's page shows nothing but that it has one. The password is kept as a
  salted scrypt hash; those already in stay; wrong guesses are limited to 10 per 15 minutes. Kept in `shared-playlists.json` too, so they show up offline.
- **Listening rooms:** *Listening room* in the sidebar — start one or paste a link / a 6-character code.
  The invite link is `…/r/<code>`. While you're in a room, the player plays the room's queue: clicking a track
  adds it to the room (or jumps to it when it's already queued), and play / pause / next / previous / seeking
  (including the media keys) go to the room, so everybody follows. Two modes:
  - *Everyone adds* — everyone adds tracks, skips and pauses;
  - *The host picks the music* — only the host adds and controls, the others listen along. The host can hand
    the room over or remove someone.

  The server keeps the clock: the position is "*x* seconds at server time *t*", and each player corrects itself
  when it drifts more than 3 s (the clock offset comes from ping round trips). Players report when a track ends;
  in *host* mode only the host's report counts, in *open* mode anyone's near the end of the track, and the server
  moves on by itself when a track is overdue. Transitions (crossfade, Mix) keep working inside a room. Shuffle and
  repeat are off there — the room's order applies. Someone who loses the connection keeps their place for 45 s;
  a room with nobody in it closes after 15 minutes.
- **The same library on every device:** once there is an account, the YouTube Music likes (the heart) and the
  tracks played go to it as well (*Settings → Online → Same library on every device*, on by default). Every
  device signed in to the account shows the same *Liked* and *Recently played*; a change reaches the others at
  once over the WebSocket. Plays from other devices show in *Recently played* but not in the statistics, which
  count only what was heard on this one. Likes waiting for a connection are kept in `library-sync-<server>.json`.
- **YouTube Music, Spotify and SoundCloud playlists on the account:** a device signed in to one of them keeps a
  copy of each of its playlists on the account — a playlist with the origin `ytmusic:<id>` / `spotify:<id>` /
  `soundcloud:<id>` (`spotify:liked`, `soundcloud:liked` for the liked tracks), replaced whenever the original changes and deleted with it — so devices
  without those sign-ins have them too. Spotify tracks go as their YouTube Music matches, found in the background
  one every 1.5 s; an unfinished copy goes up once it has a track and grows as they come. The app that made the
  copies shows the originals and hides the copies. Likes keep YouTube Music's order on the account: each one goes
  up with its place in time (`at`), and one out of place is moved. A like that leaves YouTube Music's own list
  (unliked on its website, or the video removed) leaves the account too — each device remembers its likes at the
  last sync to tell that from a like made on another device — but only after a whole liked list came from
  YouTube Music, and it never comes back to the top of *Liked*.
- **Playlist folders and hidden playlists:** the sidebar (and the home page, which is where the phone layout lists
  them) groups the playlists: the built-in lists, the user's folders (the folder button next to *New playlist*;
  a playlist's ⋯ menu → *Move to a folder…*), then one group per source — your playlists, shared, YouTube Music,
  Spotify, SoundCloud. **Ctrl + drag** a playlist in the sidebar puts it in your order (a line shows where it
  lands); dropped in a folder it joins the folder, back in its source's group it leaves it. The same **Ctrl + drag**
  on a playlist's page moves its tracks — in your own playlists and the shared ones (for everybody, through the
  server); YouTube Music, Spotify and SoundCloud playlists keep their source's order, and a sorted view says to
  turn the sorting off first. *Hide the playlist* in the same menu takes it out of the list; *Show hidden playlists* at
  the end brings them back. The layout (`{ folders, assign, hidden, order, updated }`, keyed like the playlist covers:
  `yt:<id>`, `sp:<id>`, `shared:<id>`, `user:<id>`…) is kept on the account, the newer one winning, so every
  device — the browser version too — shows the same folders.
- **Plays from every device, for the year in music:** every play that counted (30 s, or half of a shorter
  track) goes to the account with when it started and the seconds heard — YouTube Music, SoundCloud, Spotify,
  open-FLAC tracks and local files alike, since this is only what the recap shows: title, artist, album, genre,
  duration and a cover that is an address on the internet. A local file's path never leaves the computer
  (its id becomes a hash, `ListeningHistory::playKey`). A device sends its plays a couple of minutes after
  they are heard and again at the next start (`OnlineService::pushPlays`), from the start of last year on; the
  server keeps each play once, however many times it arrives (`plays` and `play_tracks` tables, at most
  150 000 plays per account). It follows *Settings → Online → Same library on every device*. Signing in to an
  account moves the device's plays along like the rest of its library.
- **Playing on another device:** the devices button on the player bar (`qml/components/DevicesPopup.qml`) lists
  the other devices signed in to the same account that are connected now, with what each plays. Picking one
  moves the music there — the current track and up to 49 after it, from where it is, local files and Spotify
  tracks as their YouTube Music versions like in listening rooms — and this device pauses.
  While a device is played from here, this one is its remote, like Spotify Connect: a pill above the player bar
  names it, and the player bar shows and drives it — its track and cover, the time (seeking included), play /
  pause, next / previous, shuffle, repeat, volume and mute. The player's own actions go there too
  (`PlayerController::setRemoteLink`, the same places the listening rooms take them over): the media keys, and a
  track clicked in any list, which plays there with the tracks after it, and *Start radio* (`radio`: of the track
  sent, or of what plays there). The Equalizer page works on any connected device's equalizer, chosen at its top
  (`Online.eqDevice`): the same graph and controls on `Online.remoteEqualizer`, an `Equalizer` that plays nothing;
  each change sends it whole (`eq`). *Play on this computer* in the devices box brings the music back.
  The box lists that device's *Up next* (the next 15 tracks and how many more follow): a click jumps to that
  track (`jump`), and a track's ⋯ menu has *Play next on …* and *Add to the queue on …* (`queueAdd`,
  `PlayerController::enqueue`). When something goes wrong there — no playback engine, a missing file, a room, none
  of the tracks playable — the device tells the one that asked (`device.notice`): for 20 s after a command, the
  player's errors and hints on the device are sent on and shown on the controlling one as "<device>: <text>".
  Each connected device sends what it plays (`device.state`: title, artist, album, a web cover, position,
  playing, volume, mute, shuffle, repeat and its equalizer — a local file's path never leaves it) when that
  changes and every 20 s while it plays; the server keeps it on the connection only and sends the account's
  devices the list (`devices`). Commands go from one device to another of the same account (`device.command`:
  `play`, `pause`, `next`, `previous`, `seek`, `volume`, `mute`, `shuffle`, `repeat`, `eqEnabled`, `eqPreset`,
  `eqPreamp`, `eqBand` (sent by 0.35–0.41), `eq`, `radio`, `jump`, `queueAdd`, `transfer` with the tracks, `takeover` —
  send your music to me, `sync`, `leave`). In a listening room only the volume, mute and equalizer ones work.
  `OnlineService::playOn`, `remoteCommand`, `deviceCommand`, `playHere`.
- **Playing on several devices at once:** *Play here too* in the devices box. The device it is pressed on leads and
  plays as usual; the others follow it (`OnlineService::setTogether`). They get its next tracks, where the current
  one is and when that was true (`sync`) after every change and every 3 s; `value: 1` in the first one asks to
  follow. A follower works out where the leader is now (`followStep`) and moves its own sound there: a seek when it
  is far off, started ahead by how long the last one took to be heard, then the last milliseconds by dropping sound
  from the buffer or putting silence in it (`AudioEngine::nudge`). `PlayerController::exactPosition` is what both
  measure with: the time of the samples heard, averaged. Two instances on one computer stay within 5 ms; what a
  sound card or a Bluetooth speaker adds after that can't be known, so each follower has a *Sound shift*.
  Crossfades are off meanwhile. Actions on a follower go to the leader; `leave` ends it from either side.
- **Computers on the home network** (`src/online/LanLink.*`, *Settings → Online*, on by default): each Everplay
  broadcasts its id, name and port (UDP 47821) every 4 s; two that may talk open a WebSocket (TCP 47822, or any free
  port when it's taken) and exchange the same `device.*` messages without the server, with or without an account.
  Before that both prove they know a common secret (HMAC of a nonce): one made when the person at the other computer
  allows it, once, or for devices of one account a key that travels in `device.state` (`lanKey`), with no question.
  Nothing but the name is told to others, requests from web pages (an `Origin`) are refused, and tracks that come
  this way are checked like on the server. The link isn't encrypted. Windows asks once to let Everplay through the
  firewall; either side can open the link, so one that's let through is enough when its broadcast arrives.
  Two instances with their own `EVERPLAY_PROFILE` test it on one computer: `--tour-lan-guest` in one,
  `--tour-lan "<query>"` in the other (`--tour-lan-code <pairing code>`, `--tour-lan-off` for the server's way).
- **More devices on one account:** *Link another device* shows an 8-character code (valid 10 minutes, single
  use); *I have a code* on the other device (the desktop app, the Android app or the browser version) signs it in
  to that account, with its library, shared playlists and rooms — no password needed, and what the device had
  moves into the account as when signing in.
- **Links open Everplay:** `everplay://` (and `nokturn://`, used by the server's link pages) is registered for the current user on startup (Windows: `HKCU\Software\Classes\everplay`,
  removed by the uninstaller; Linux AppImage: a hidden `everplay-links.desktop` + `xdg-mime`; installed from
  source: `MimeType` in `everplay.desktop`). A link opened while Everplay runs goes to the running window.
- `EVERPLAY_SERVER=<url>` points at another server (testing), *Settings → Online → Server* permanently.
  `EVERPLAY_ONLINE_DEBUG=1` logs room states, what the player is told and what it reports.
  `--tour <dir> --tour-online "<room>;<playlist>;<share>"` walks through it against a server.
  `--tour <dir> --tour-library "<pair code>"` links a test profile with a code and checks the synced library.
  `--tour <dir> --tour-folders "<pair code or ->"` makes a folder, hides a playlist and shows the hidden ones.
  `--tour <dir> --tour-account "<login>;<password>"` gives a new account a login, changes the password, signs out
  and in again.

## Server (VPS)

The server is Python 3 + aiohttp with SQLite (accounts, share links, shared playlists); listening rooms live in
memory. Behind nginx with a Let's Encrypt certificate it takes a few MB of RAM.

1. Point the subdomain at the VPS: an `A` record (and `AAAA` for IPv6) `nokturn.404piwko.wtf → <VPS address>`.
2. On the VPS (Ubuntu 22.04 / 24.04):

   ```bash
   git clone https://github.com/zr3mb/Everplay.git && cd Everplay
   sudo ./server/install.sh --email you@example.com      # e-mail for Let's Encrypt expiry notices (optional)
   ```

   It installs nginx, certbot and Python, creates the `everplay` system user, puts the code in
   `/opt/nokturn-server` (with its own venv), the database in `/var/lib/nokturn/nokturn.db`, the settings in
   `/etc/nokturn-server.env`, a hardened `nokturn-server` systemd service on `127.0.0.1:8710`, the nginx site
   (with WebSocket proxying for `/api/v1/ws`) and the certificate; ports 80/443 are opened in ufw if it's active.
   `--domain <name>` uses another domain, `--no-tls` stays on plain HTTP, `--uninstall` removes the service and
   the site (the data stays).
3. Update: `git pull && sudo ./server/install.sh` (the database is kept).

Logs: `journalctl -u nokturn-server -f`. Backup: `sqlite3 /var/lib/nokturn/nokturn.db ".backup /root/nokturn.db"`.
Locally: `cd server && pip install -r requirements.txt && python3 -m nokturn_server --db /tmp/n.db --public-url http://127.0.0.1:8710`
(then `EVERPLAY_SERVER=http://127.0.0.1:8710` for the app). Tests: `cd server && python3 -m unittest discover -s tests`.

API (`/api/v1`, JSON, `Authorization: Bearer <token>`, `X-Nokturn-Device: <device name>`): `POST /register`,
`GET|PATCH|DELETE /me`, `POST /account` (a login and a password for the account, or a new one; answers with the
recovery key), `POST /account/login|recover|password|recovery|logout`, `GET /account/devices`,
`DELETE /account/devices/<id>`, `POST /me/pair`, `POST /pair`, the library (`GET /library`,
`POST|DELETE /library/liked`, `POST|DELETE /library/history`, `PUT /library/organizer`,
`POST|GET /library/plays` — the plays of every device, for the year in music),
`POST /shares`, `GET /shares/<code>`, `GET|POST /playlists`, `GET|PATCH|DELETE /playlists/<id>`,
`POST /playlists/<id>/join|leave|tracks`, `DELETE /playlists/<id>/tracks/<entry>`,
`POST /playlists/<id>/tracks/<entry>/move`, `GET /rooms/<code>` (preview), `GET /health`. Rooms run over the
WebSocket `/api/v1/ws`: `room.create`, `room.join`, `room.leave`, `room.add`, `room.remove`, `room.move`,
`room.play`, `room.pause`, `room.resume`, `room.seek`, `room.next`, `room.previous`, `room.ended`, `room.mode`,
`room.host`, `room.rename`, `room.kick`, `device.state`, `device.command`, `ping`; the server answers with the
whole room (`room`), the account's connected devices (`devices`), a command from another device (`device.command`), `room.left`,
`playlist` / `playlist.removed` (a shared playlist changed) and `error`. The pages `/t/<code>`, `/r/<code>`,
`/p/<id>` are in Polish or English depending on the browser. Requests are rate-limited per address and account.

## Plugins

The **Plugins** page installs extras written in QML: animated wallpapers that move with the music,
overlays, colour themes and logic that restyles the interface. They come from the catalog on the
Everplay server (`/plugins/index.json`, every archive checked against its SHA-256) or from a `.zip`
file, and live in `<data>/plugins/<id>`. A plugin runs with the app's rights, so every install asks
first.

- Writing one: [docs/plugins.md](plugins.md) ([po polsku](plugins.pl.md)).
- Examples: [`plugins/`](../plugins) — a spectrum wallpaper with settings, two themes, an overlay.
- The catalog: `python plugins/build-catalog.py` packs `plugins/` into `dist/plugins`; those files go
  to `/var/lib/nokturn/plugins` on the server.
- Code: `src/PluginManager.*` (install, catalog, settings), `qml/components/PluginHost.qml` (where
  plugins draw), `qml/pages/PluginsPage.qml`.

## Lyrics — how it works

- **Where:** the *Lyrics* tab in the "Now playing" panel (or the button with text lines on the player bar)
  and a column next to the cover in full-screen mode. With timed lyrics the current line is highlighted
  and scrolled to the center, and clicking a line seeks the track. When the timed lyrics belong to a different
  version (e.g. a music video with an intro), *Earlier* / *Later* under them shift the timing by 0.5 s —
  remembered per track.
- **Where from (in order):**
  1. **YouTube Music** — first the timed version (requested as the `ANDROID_MUSIC` mobile client, because the
     website doesn't provide it — without the account's website cookies, with them it gets no timing), then plain
     text from the *Lyrics* tab. `EVERPLAY_LYRICS_DEBUG=1` prints what the timed request returned. For local files the track is first
     looked up by artist and title (with a ±12 s duration check, so a live version isn't picked).
  2. **Local file** — an `.lrc` next to the track (timed) or the `LYRICS` / `UNSYNCEDLYRICS` tag.
     A local timed `.lrc` wins over plain text from YouTube.
  3. **[LRCLIB](https://lrclib.net)** — when there's still no timing (no lyrics, or plain text only): an exact
     lookup by artist, cleaned title, album and duration (±2 s), then a search where timed lyrics and the closest
     duration (±12 s) win. Its timed lyrics replace plain text; its plain text is used only when nothing else was
     found. Works for YouTube, Spotify and local tracks.
  4. **Lyrics sites and descriptions** (`LyricsSearch`) — when there are still no lyrics at all. All at once:
     [NetEase Cloud Music](https://music.163.com), [QQ Music](https://y.qq.com) and [Kugou](https://www.kugou.com)
     (timed LRC, kept timed only when the duration matches within 3 s; title and credit lines dropped),
     [Musixmatch](https://www.musixmatch.com) (the song page, by artist and title),
     [Tekstowo.pl](https://www.tekstowo.pl), [Genius](https://genius.com), [lyrics.ovh](https://lyrics.ovh)
     and the description of the YouTube video or SoundCloud track (the longest block of short lines without
     links, hashtags or credits). Timed lyrics win, then the sites in that order, the description last. A result
     must name the same artist and title; titles of re-uploads are cleaned first ("slowed + reverb", "[33Hz]",
     "Rebassed by…", "prod."), and an "Artist - Title" upload title is tried before the channel's name.
     Only after this does the lyrics panel offer to recognize the lyrics from the recording.
- **Plain lyrics are tidied** (`Lyrics::tidyText`, whatever their source) so they hold what is sung, as many
  times as it's sung — what alignment needs to time them: section headers ("[Chorus]", "Ref.:", "Zwrotka 2:")
  become verse breaks, a chorus only named again ("Ref.", "[Chorus x2]") is written out as it was the first
  time, repeat marks repeat their line ("… (x2)") or verse ("2x" under it), and guitar chords are dropped.
- **Cache:** `lyrics\<sha1>.json` in the data directory. Missing lyrics are remembered for 3 days. Cache version 5:
  plain or aligned lyrics whose text tidying would change are fetched (and timed) again once; version 4 did
  the same for "missing" entries, version 3 for LRCLIB and untimed YouTube lyrics.
- **Results of whisper** (recognized lyrics, and timing made before 0.25.0 replaced whisper with forced
  alignment) can be removed: one track at a time under its lyrics, or all at once in *Settings → Lyrics*.
  An entry made by the aligner carries `"engine": "aligner"`; unmarked timing stored before 0.25.0's release
  counts as whisper's.

### Automatic timing (alpha)

With *Settings → Lyrics → Automatic timing* on, lyrics without timestamps get them and synced lyrics get the time
of every word (the word-by-word highlight):

- Runs **locally** with [CrispASR](https://github.com/CrispStrobe/CrispASR), downloaded from the settings in a
  pinned release (v0.8.50, the Vulkan build: any graphics card with a current driver, or the CPU; the CPU-only
  build when the Vulkan one doesn't start). Its models come from Hugging Face at fixed revisions. Every file is
  checked against a SHA-256 written in `SpeechEngine.cpp`; the package is unpacked with `tar` (built into
  Windows 10/11).
- **Forced alignment** instead of recognizing the singing: the lyrics are known, so the CTC aligner
  (`canary-ctc-aligner-q5_0`, 461 MB, 25+ European languages) only finds where each of their words is sung:
  `crispasr --align-only -am <aligner> --text-file <lines> --align-granularity segment` returns one segment with
  word times per line. `LyricsAligner::fromLineWords` maps those words back onto the line's text. The aligner
  places a word about 250 ms after the singer starts it, so every time is moved that much earlier.
- **Vocal separation** with a graphics card: `crispasr --separate` with Mel-Band RoFormer
  (`mel-band-roformer-vocals-f16`, 457 MB) leaves only the vocals first, which is what makes the timing
  accurate. On the CPU it takes far too long, so without a graphics card the whole mix is aligned.
- Measured against hand-timed lyrics: separated vocals + the aligner put 97% of lines within
  0.5 s and every line within 1 s (12 tracks; 84% / 93% on 28 further tracks with LRCLIB timing as the
  reference), against 80% / 91% for whisper `medium` + text matching. On the whole mix the aligner reaches
  about 88% / 90%.
- Flow: Qt Multimedia decodes the track (a file or a YouTube stream) to WAV (44.1 kHz stereo for the
  separator, 16 kHz mono otherwise) → separation (graphics card) → alignment. A separation failure falls back to
  the mix, a graphics card failure to the CPU. A track takes about 20–60 s with a graphics card, a few seconds
  without.
- Synced lyrics keep their line times and get the words inside each line. When the aligned lines are off from
  them by more than 1.5 s (median), the lyrics were timed for another cut of the track (LRCLIB has some), and
  the aligned timing replaces them.
- **Lyrics recognition** (a track nobody has lyrics for, a button in the lyrics panel, test feature): a whisper
  ggml model (`base` 142 MB, `small` 466 MB, `medium` 1.5 GB; Hugging Face, SHA-256 from `lfs.oid`) through
  CrispASR's whisper backend: `-ml 1 -sow -mc 0 -bs 3 -oj` returns words with timestamps (no text carried
  between windows, so a repeated chorus can't loop; the language comes from `-dl --lid-model <model>` on two
  pieces from the middle of the track), and `LyricsAligner::fromTranscription` builds the lines. Needs at least
  4 CPU threads and 8 GB of RAM, or a graphics card.
- The result goes to the cache, so each track is aligned only once. Changing the track stops the job.
  The CPU and CUDA builds of whisper.cpp that earlier versions downloaded are deleted on start.

## Structure

| Path | Contents |
|---|---|
| `src/TrackModel.*` | Track list model (`QAbstractListModel`) |
| `src/LibraryScanner.*` | Folder scanning on a worker thread: TagLib, covers, color palette, cache (de)serialization |
| `src/Library.*` | `Library` singleton: folders, scanning, albums, artists, playlists, search |
| `src/PlayerController.*` | `Player` singleton: two QMediaPlayer decks, queue, history, mixing, saving state |
| `src/SpectrumAnalyzer.*` | FFT (2048, Hann window) from `QAudioBufferOutput` → 48 logarithmic bands |
| `src/AppPaths.h` | Data directory and settings (`settings.ini`) |
| `src/Language.*` | `Language` singleton and the JSON translator (`i18n/*.json`), live language switching |
| `src/Updater.*` | `Updater` singleton: updates from GitHub Releases |
| `src/youtube/BrowserLogin.*` | Sign-in window in Chrome/Edge/Brave + DevTools Protocol (WebSocket) |
| `src/youtube/YtCookies.*` | Cookies: encryption (DPAPI / Secret Service), `SAPISIDHASH`, cookies.txt export |
| `src/youtube/YtMusicApi.*` | InnerTube client and response parser (tracks, playlists, account) |
| `src/youtube/StreamResolver.*` | yt-dlp: download with SHA-256 verification, stream URLs, cache |
| `src/Playlists.*` | `Playlists` singleton: the user's playlists — local (`playlists.json`) or on YouTube Music |
| `src/spotify/SpotifyService.*` | `Spotify` singleton: sign-in, playlist / liked songs sync, YouTube Music matching |
| `src/spotify/SpotifyWebLogin.*` | Spotify sign-in window + web player token through the DevTools Protocol |
| `src/openmusic/OpenMusicService.*` | `OpenMusic` singleton: FLAC from the Internet Archive and Wikimedia Commons — search, albums, playback, saving files into the library |
| `src/youtube/YouTubeService.*` | `YouTube` singleton for QML: account state, sync, library cache |
| `src/audio/AudioEngine.*`, `src/audio/Equalizer.*` | Custom output path: deck mixer (transition styles), buffer + `QAudioSink`, 7-band parametric equalizer |
| `src/lyrics/Lyrics.*` | Lyrics structure, LRC parser, cache (de)serialization |
| `src/lyrics/LrcLib.*` | LRCLIB client: exact lookup, then a search by duration |
| `src/lyrics/LyricsAligner.*` | Line and word times from forced alignment or from a transcription |
| `src/lyrics/SpeechEngine.*` | CrispASR: download with SHA-256 verification, decoding to WAV, vocal separation, alignment, transcription, graphics card detection |
| `src/lyrics/LyricsService.*` | `Lyrics` singleton for QML: lyric sources, cache, current line, alignment (alpha) |
| `src/online/OnlineService.*` | `Online` singleton: the server account, share links, shared playlists, listening rooms (WebSocket, driving the player), `everplay://` links |
| `src/platform/Lighting.*` | `Lighting` singleton: a colour from the music for OpenRGB and Razer Chroma devices |
| `src/platform/TvVisualizer.*`, `src/platform/tv/` | `TvVisualizer` singleton: the visualizer page and its stream for a TV's browser |
| `src/platform/DiscordPresence.*` | `Discord` singleton: Discord IPC (Rich Presence), "Listening" status |
| `src/platform/WindowsMediaControls.*`, `WinRtMedia.h` | Windows: SMTC (media flyout, lock screen) and media keys |
| `src/platform/EarlyGraphics.*` | Windows: the window's Direct3D 11 device made while the app starts, its background before the first frame |
| `src/platform/Mpris.*` | MPRIS 2 on Linux (D-Bus): media keys, system panel controls |
| `src/TagLibPath.h` | File path for TagLib (wchar_t on Windows, file system bytes on Linux) |
| `src/Prefs.*` | `Prefs` singleton for QML: typed reading/writing of `settings.ini` (appearance, wizard) |
| `src/MemoryTrim.*` | `Memory` singleton: gives freed memory back to the system after a page closes, the library is rebuilt or the window is minimized |
| `i18n/` | Translations: `pl.json` (Polish), `en.json` (English plural forms) |
| `scripts/check_translations.py` | Translation completeness check |
| `server/` | The online server: `nokturn_server/` (aiohttp app, SQLite, rooms, link pages), `install.sh` for Ubuntu, tests |
| `packaging/brand/` | The logo (`everplay-logo.png`) and `make_icons.py`, which makes every icon from it: the Windows `.ico`, the Linux SVG, the setup's picture, the window icon; `--android` / `--web` for the other platforms |
| `packaging/linux/` | `.desktop` file, SVG icon, metainfo (AppStream) |
| `packaging/windows/` | The setup (`setup/`), the package it downloads (`make_payload.py`), the icon |
| `qml/onboarding/` | First-run wizard: steps, animated layout thumbnails (`LayoutPreview`), transition preview |
| `qml/Main.qml` | The window alone, so it appears at once; `qml/Shell.qml` is everything in it, built after the first frame |
| `qml/Theme.qml` | Palette, fonts, animation timings; the accent smoothly follows the cover |
| `qml/Nav.qml` | Navigation (back/forward history), panel state, notifications |
| `qml/Icons.qml` | Vector icons (SVG paths) |
| `qml/layout/` | Title bar, sidebar, player bar, "Now playing" panel, full-screen mode |
| `qml/pages/` | Home, Search, Library, Playlist/Album/Artist, Sources, Settings, Equalizer, Stats, Year in music (`WrappedPage`), Listening room |
| `qml/components/` | Reusable components (covers, buttons, sliders, visualizer, cards…) |

## Keyboard shortcuts

| Shortcut | Action |
|---|---|
| Space | Play / pause |
| Ctrl + → / ← | Next / previous track |
| Ctrl + K, Ctrl + F | Search |
| Alt + ← / → | Back / forward |
| F11, Esc | Full-screen mode / exit |

## Next steps

1. Radio and URL streams (Qt Multimedia supports HTTP/Icecast).
2. Custom playlists, a track context menu, drag and drop in the queue.
3. Watching folders (QFileSystemWatcher) instead of scanning at startup.
4. YouTube Music: home page with YouTube Music's own mixes and shelves.
