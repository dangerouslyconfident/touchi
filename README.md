# touchi

Edge gestures for any laptop touchpad. Slide a finger along an edge of the touchpad to change the volume or screen brightness, skip through a video, scroll, flip between tabs, apps or desktops, zoom, or press any keys you like. Premium laptops from Huawei and ASUS do this with their own drivers. touchi brings it to every Windows precision touchpad, and to Linux (see [Linux](#linux)).

![Demo: sliding a finger along the right, left and bottom edges of the touchpad changes the volume, the brightness and the position in a video, while the settings window shows the finger on the touchpad and touchi's popup shows each change](docs/demo.gif)

## What it does

- **Four edges, each with its own job.** The defaults are brightness on the left, volume on the right and seeking through video along the top. The bottom edge does nothing until you give it a job. Each edge can be set to:
  - volume
  - brightness
  - seek video (arrow keys)
  - next/previous track
  - zoom (Ctrl + scroll)
  - scroll: smooth, following your finger, and a quick flick glides on after you lift, like two-finger scrolling
  - switch tabs
  - switch apps: like Alt+Tab, the switcher stays open while your finger is down and you switch by lifting it
  - switch virtual desktops
  - the volume of just the app in front, as in Windows' volume mixer (system volume on Linux)
  - any key combination you record
- **Different actions in different apps.** Give an app its own edges, for example tabs along the top in your browser and seeking in your video player. Or turn every edge off while a game is in front. (Windows.)
- **Fine or fast, as you like.** Turn on *speed-sensitive* for an edge and slow slides make small, precise changes while quick ones cover the whole range, like pointer acceleration.
- **Works with any precision touchpad.** It reads the touchpad's real size, so a swipe feels the same on a small pad as on a large one.
- **Leaves normal pointing alone.** While you slide along an edge, the pointer stays still. If your finger heads into the middle of the pad instead, the pointer catches up with no lost movement. Clicks, taps and two-finger gestures aren't affected.
- **Ignores palms and resting thumbs.** A hand resting on the touchpad doesn't trigger anything:
  - Touches the touchpad reports as palms, or as bigger than a fingertip, are ignored until they lift.
  - If a swipe turns out to be a palm partway through, it's cancelled and the volume or brightness goes back to where it was.
  - A touch that rests on an edge without sliding is let go after a moment.
  - A thumb parked on the pad stops counting as a finger, so it doesn't get in the way of a swipe with another finger.
  - Swipes that start right after you type are ignored (half a second by default; you can change it or turn it off). touchi only notes *that* a key was pressed, never which one.
- **Steady.** While your finger holds still, the touchpad's tiny jitter doesn't nudge the level back and forth.
- **Brightness on any screen.** It changes the laptop's own panel, and external monitors that support DDC/CI. Whichever screen the pointer is on is the one that changes.
- **A popup you can style.** Choose:
  - one of four styles: bar, vertical, tile or minimal;
  - one of nine places on the screen, or have it follow the edge you swiped;
  - size, background opacity and how long it stays up;
  - light or dark, and its accent colour;
  - whether the number shows.

  The settings page previews your choices, and "Try it" shows the real popup.
- **Light and dark.** The settings window, popup and tray menu follow Windows, or whichever theme you pick. On Windows 11 the window uses Mica.
- **Admin mode.** Windows blocks key presses sent to apps running as administrator. Turn on "Work in apps running as administrator" and touchi runs as administrator too. Windows asks once. "Start with Windows" then uses a scheduled task, so it doesn't ask at every sign-in.

![Popup settings, in light mode](docs/settings-popup.png)

The four popup styles, in light and dark:

![Every popup style showing a level, a step count and an error, in light and dark](docs/popups.png)

## Install

Download it from the [Releases](../../releases) page. There are two versions:

- **`touchi-setup-<version>.exe`** (recommended). It installs for your account only, so it doesn't need admin rights. It adds touchi to the Start menu and to Settings > Apps, and it can start touchi when you sign in. Running a newer setup later upgrades in place and keeps your settings.
- **`touchi-<version>-portable.zip`**. Unzip it anywhere and run `touchi.exe`. Nothing is installed. Settings are kept in the `settings.ini` beside it.

The downloads aren't code-signed yet, so the first time, Windows SmartScreen may say it "protected your PC". Choose **More info**, then **Run anyway**. Each release lists SHA-256 checksums in `SHA256SUMS.txt` if you want to check your download.

To uninstall, go to Settings > Apps > Installed apps > touchi. It asks whether to delete your settings too. For scripts and winget, `touchi-setup-<version>.exe /VERYSILENT` installs without any questions.

## Requirements

- Windows 10 or 11.
- A **precision touchpad**: nearly every laptop from the last several years has one. To check, look for a "Touchpad" page with gesture settings in Settings > Bluetooth & devices. Older touchpads that rely on Synaptics or ELAN's own drivers instead can't be read.
- On Linux: a multitouch touchpad (any laptop from the last decade), and a desktop that handles volume and brightness keys. See [Linux](#linux).

## Using it

Open touchi from the Start menu, or run `touchi.exe`. It sits in the notification area:
- Click its icon for settings.
- Right-click it to turn edge gestures off or quit.

The first time it runs, it opens the settings window. Running it a second time opens the settings of the copy that's already running.

The settings window has four pages:

- **Edges.** Shows a live picture of your touchpad, with your fingers on it. Click an edge, or pick it from the tabs, and choose its action. Each edge also has these settings:
  - **Zone width:** how far in from the edge a swipe may start.
  - **Change for a full-length swipe** (volume and brightness): how much one swipe along the whole edge changes the level.
  - **Slide distance per step** (other actions): how far you slide for each key press. For scrolling, it's the distance per notch of a mouse wheel.
  - **Reverse direction.** For scrolling, this makes the page move against your finger, like a mouse wheel.
  - **Speed-sensitive:** slow slides make fine changes, quick ones big changes.

  The **All apps** button at the top right picks whose edges you're editing. Choose **Use different actions in an app** to give one of the apps that are open (or any program, with **Browse**) its own edges. They start as a copy of the main ones, and changes apply only while that app is in front. To keep touchi out of the way in a game, add the game, then choose **Turn every edge off** in the same menu.

  Below the touchpad picture, **Ignore swipes right after typing** sets how long swipes are ignored after a key press: off, 0.25, 0.5 or 1 second. Palms and resting fingers show on the picture as hollow rings.
- **Popup.** Everything about the popup, with a live preview.
- **General.**
  - App theme.
  - Start with Windows.
  - Admin mode.
  - Where the settings file is.
  - Restore defaults.
- **About.** Your touchpad's details, whether it's running as administrator, and how the gestures work.

Keyboard: Tab moves between controls, the arrow keys change them, Ctrl+Tab switches pages and Esc closes the window.

### Settings file

Settings are saved as they change, to `%APPDATA%\touchi\settings.ini`. If a `settings.ini` sits next to the `.exe`, that one is used instead, which makes the app portable. The file is plain text with comments. You can edit it by hand at any time: touchi notices when it's saved and applies it straight away.

An app's own edges are kept in a section named after its program file, with each edge's settings prefixed by the edge:

```ini
[app: vlc.exe]
name = VLC media player
top.action = seek
top.step_mm = 4
bottom.action = scroll
```

Anything a section leaves out is the same as on the main edges.

### Command line

| Option | What it does |
| --- | --- |
| `--background` | Start in the tray without opening any window (what "Start with Windows" uses). |
| `--settings` | Open the settings window. |
| `--page edges\|popup\|general\|about` | Open the settings window on that page. |
| `--enable`, `--disable`, `--toggle` | Turn edge gestures on or off in the copy that's running (or in the settings file, if none is). Handy for a keyboard shortcut. |
| `--quit` | Close the copy that's running, even one running as administrator (the installer uses this before upgrading). |
| `--uninstall` | Close the running copy and turn off "Start with Windows" for this copy (the uninstaller uses this). |

## Linux

touchi also runs on Linux, as a background program without a settings window: you set it up in a text file. It's new. It has been tested on virtual touchpads in CI, so reports from real hardware are very welcome.

It reads the touchpad directly (evdev) alongside your desktop, and acts by pressing keys on a virtual keyboard:
- volume and brightness keys;
- arrows, for seeking;
- media keys, for tracks;
- Ctrl+= and Ctrl+-, for zoom;
- Ctrl+Tab, for tabs;
- Alt+Tab with Alt held while your finger is down, for switching apps;
- Ctrl+Alt+arrows for switching desktops (Meta+Ctrl+arrows on KDE);
- your own key combinations.

Scrolling turns the wheel of a virtual mouse instead, in high-resolution steps where your kernel and desktop support them. The mouse only exists while an edge is set to scroll.

Your desktop does the rest, with its own volume and brightness popups. It works the same on Wayland and X11, on GNOME, KDE and others. Volume and brightness move in steps of one key press per 5 points of the swipe. Your desktop decides how much each press changes.

### Install on Linux

Each release has packages for x86-64:
- `touchi_<version>_amd64.deb` for Debian, Ubuntu, Mint and the like: `sudo apt install ./touchi_<version>_amd64.deb`
- `touchi-<version>-1.x86_64.rpm` for Fedora, openSUSE and the like: `sudo dnf install ./touchi-<version>-1.x86_64.rpm`
- `touchi-<version>-linux-x86_64.tar.gz` for anything else: `sudo tar -C / -xzf touchi-<version>-linux-x86_64.tar.gz`, then `sudo udevadm control --reload && sudo udevadm trigger`

The packages install the udev rule and load it.

To build it yourself instead, you need a C++20 compiler and CMake (on Debian or Ubuntu: `sudo apt install build-essential cmake`).

```sh
git clone https://github.com/dangerouslyconfident/touchi && cd touchi
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
sudo cmake --install build          # touchi, its udev rule and its systemd user service
sudo udevadm control --reload && sudo udevadm trigger
```

Either way, sign out and back in once, then start touchi, now and at every sign-in:

```sh
systemctl --user daemon-reload
systemctl --user enable --now touchi
```

`touchi --list` shows what touchi can see: touchpads, keyboards, and whether it can press keys. `touchi --live` prints your fingers and gestures as you touch the pad, without pressing anything. `touchi --disable`, `--enable` and `--toggle` turn gestures off and on; bind `touchi --toggle` to a keyboard shortcut in your desktop's settings if you like.

### Permissions

touchi needs to read the touchpad and to create the virtual keyboard (`/dev/uinput`). The udev rule (`packaging/linux/70-touchi.rules`) gives both to the person signed in at the computer, the same way Linux gives them the sound card. Other users and remote logins don't get them.

"Ignore swipes right after typing" also needs to see key presses. That means reading the keyboard, which the rule doesn't allow by default, because it would let any program you run read your keyboard. To turn it on, remove the `#` from the keyboard line in `/etc/udev/rules.d/70-touchi.rules` and reload udev as above. Without it, the rest of palm rejection still works.

### Settings on Linux

The settings are in `~/.config/touchi/settings.ini`, which is the same format as on Windows (touchi writes the defaults the first time). touchi reloads the file whenever it's saved. The popup, theme and admin settings, and apps' own edges, only apply on Windows: Linux has no general way to tell which app is in front.

If you use your touchpad's edge scrolling (instead of two-finger scrolling), turn it off, or it will scroll while you swipe the right edge.

## Building

The build needs:
- a C++20 compiler (built and tested with MinGW-w64 GCC 15 from MSYS2's UCRT64 environment);
- CMake 3.20 or newer.

Nothing else is required.

```sh
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build -j 8
ctest --test-dir build        # the gesture engine and settings tests
```

On Linux, the same commands build the Linux version (see [Install on Linux](#install-on-linux)). `sudo tests/linux/e2e.sh build` then tests it end to end on a virtual touchpad.

On Windows, the build produces three programs in `build/`:
- `touchi.exe`: the app, a single self-contained file.
- `touchi-diag.exe`: a console companion (see below).
- `gesture_tests.exe`: unit tests for the gesture engine and the settings file.

The code also aims to build with MSVC (`/W4`), but that hasn't been tried.

### Release files

```sh
cmake --build build --target dist
```

This writes both downloads to `build/dist/`:
- `touchi-<version>-portable.zip`.
- `touchi-setup-<version>.exe`. Building it needs [Inno Setup](https://jrsoftware.org/isinfo.php) 6.7 or newer (`winget install JRSoftware.InnoSetup`). The script is `installer/touchi.iss`, and its artwork is drawn by `touchi-diag installer-art`.

The version comes from `project(touchi VERSION …)` in `CMakeLists.txt`. It's used for the `.exe`'s version details, the About page and the file names.

### Making a release

1. Set the new version in `CMakeLists.txt` and commit.
2. Tag the commit and push the tag: `git tag v0.4.0`, then `git push origin v0.4.0`.
3. The GitHub Actions workflow in `.github/workflows/release.yml` builds everything and runs the unit tests. It tests the installer it built with `installer/test-installer.ps1`, which installs, upgrades while touchi runs, uninstalls, and checks each step. It also builds the Linux packages on Ubuntu 22.04 and runs the Linux end-to-end test.
4. Only if all of that passes does it publish the release, with the installer, the portable zip, the Linux packages and `SHA256SUMS.txt`.

Running the workflow by hand from the Actions tab builds and tests the same files without releasing anything. The files are attached to the run.

To test an installer on your own machine, run `pwsh installer/test-installer.ps1 build/dist/touchi-setup-<version>.exe`. It closes a running touchi and won't run if touchi is already installed. It leaves your settings alone.

## touchi-diag

`touchi-diag` helps when something doesn't work, and it draws the images in this README.

| Command | What it does |
| --- | --- |
| `touchi-diag` | Lists touchpads (size, resolution, how they report fingers), displays and audio. |
| `touchi-diag live [seconds]` | Prints each finger (with its size and whether it's a palm or resting) and every gesture, with the finger's speed, as you touch the pad. |
| `touchi-diag bench` | Times the hot paths on this machine: reading touchpad reports, the gesture engine, finding the app in front, and opening the volume and brightness controls. |
| `touchi-diag watch-test` | Checks that touchi would notice a change to its settings file. |
| `touchi-diag osd <kind> [value] [style] [position] [theme] [size%]` | Shows the popup, e.g. `touchi-diag osd volume 40 vertical right dark`. |
| `touchi-diag popups <file.png>` | Draws every popup style into one image. |
| `touchi-diag installer-art <dir>` | Draws the installer's artwork (the release build does this itself). |
| `touchi-diag ui <prefix> [steps…]` | Builds the settings window offscreen with test hooks (nothing is shown or saved), runs scripted clicks and keys, and saves snapshots. `shot:<name>` waits for animations to finish; `frame:<name>` doesn't; `app:<exe>` shows an app's own edges. |
| `touchi-diag icon <file.ico>` | Writes the app icon (`res/app.ico` was made this way). |
| `touchi-diag task-test` | Checks that Windows accepts the sign-in task, using a throwaway copy that is deleted again. |

## How it works

- **Reading the touchpad.** It reads the touchpad through Windows raw input, using the HID digitizer reports. It handles both "parallel" and "hybrid" report modes and takes the pad's physical size from the HID descriptor. HID descriptors don't say where each value sits in a report, so touchi asks Windows' HID parser once, by writing test values and seeing which bits change. It then reads reports directly, about five times faster, after checking on 200 random reports that it reads them exactly as the parser does. On Linux it reads evdev's multitouch events instead.
- **The gesture engine** is in `src/core/`. It's plain C++ with no Windows headers, shared by Windows and Linux. A finger that lands in an edge zone is a *candidate*. It becomes a gesture once it has been down 60 ms and moved 3 mm, mostly along the edge. If it heads inward it's handed back as a pointer move. A second finger, a click or a lift ends things cleanly. During a gesture, travel along the edge goes through a 0.25 mm dead band, so sensor jitter doesn't move the level, and the finger's speed is tracked for speed-sensitive edges. The unit tests cover these cases, and a randomized test throws thousands of made-up touches at the engine to check it never loses track.
- **Palm rejection** is in the engine too:
  - Contacts flagged as palms, or reported as 25 mm across or bigger, stay ignored until they lift, even if the flag flickers.
  - A gesture whose finger becomes a palm is cancelled.
  - A touch resting 600 ms without sliding is let go.
  - Another contact that stays put for 400 ms is resting, and doesn't count as a finger until it moves.
  - Touches that start soon after a key press are ignored.
- **Apps' own edges.** When a touch starts, touchi looks up the program in front (seeing through the host process of Store apps) and uses its edges if it has some. The lookup is cached, so it only costs anything when you've switched apps.
- **Holding the pointer still.** A low-level mouse hook holds the pointer while a finger is a candidate. If the touch turns out to be ordinary pointing, the held movement is replayed. The hook is only installed while it's holding the pointer, so the rest of the time mouse input never passes through touchi. (On Linux the pointer isn't held yet.)
- **Threads.** Input, the gesture engine and the hook run on their own high-priority thread. Actions run on a worker thread, because brightness calls can take tens of milliseconds. The UI thread only draws.
- **The actions:**
  - Volume uses Core Audio.
  - Brightness uses WMI for the built-in panel and DDC/CI for external monitors. Both take a few milliseconds to open, so touchi opens them as soon as a finger lands on their edge, while the engine is still deciding, and the swipe responds from its first millimetre.
  - Keys, zoom and scrolling use `SendInput`. Scrolling sends fractions of a wheel notch, as precision touchpads do, and keeps gliding after a quick flick, slowing down over about a third of a second.
- **Drawing.** The settings window and the popup are drawn with Direct2D and DirectWrite. They share one popup renderer, so the preview shows exactly what you'll get.
- **Staying light.** When nothing is touching the pad, touchi sleeps and uses no CPU. It gives memory back when it's idle.
  - The popup draws at most once per screen refresh, on the CPU.
  - Its shadow and background are drawn once and reused, so a swipe costs about a third of the CPU it used to.
  - On Linux, touchi waits in `epoll` and reloads its settings only when the file changes.

```
src/core/     gesture engine, palm rejection, settings file, Linux event parsing (portable)
src/win/      Windows: touchpad input, actions, popup, tray, settings window
src/win/ui/   the small Direct2D widget set the settings window is built from
src/linux/    Linux: evdev input, virtual keyboard, the background program
tests/        unit tests for src/core; tests/linux: end-to-end test on a virtual touchpad
packaging/    the Linux udev rule and systemd user service
res/          icon, manifest and version details
installer/    the Inno Setup script for touchi-setup.exe
docs/         README images, drawn by touchi-diag
.github/      CI (Linux and Windows) and the release workflow
```

## Known limits

- **Only precision touchpads.** Touchpads that use older vendor drivers don't report fingers to Windows, so the app can't read them.
- **Admin apps.** Without admin mode, gestures that press keys don't reach apps running as administrator. Volume and brightness work everywhere.
- **Screen readers.** The settings window is drawn by the app itself, so screen readers can't read it. Keyboard navigation does work. The settings file is a plain-text alternative.
- **Linux is new.** There's no settings window and no popup of touchi's own (your desktop shows its own popups), the pointer isn't held still while you swipe, and apps can't have their own edges. Desktop switching uses the default shortcuts of GNOME, KDE, Cinnamon, Xfce and MATE; on other desktops, use custom keys. There's no macOS version.

## License

MIT. See [LICENSE](LICENSE).
