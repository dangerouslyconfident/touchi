# touchi

Edge gestures for any Windows laptop with a precision touchpad. Slide a finger along an edge of the touchpad to change the volume or screen brightness, skip through a video, flip between tabs, zoom, or press any keys you like. Premium laptops from Huawei and ASUS do this with their own drivers. touchi brings it to every Windows precision touchpad.

![Demo: sliding a finger along the right, left and bottom edges of the touchpad changes the volume, the brightness and the position in a video, while the settings window shows the finger on the touchpad and touchi's popup shows each change](docs/demo.gif)

## What it does

- **Four edges, each with its own job.** The defaults are brightness on the left, volume on the right and seeking through video along the top. The bottom edge does nothing until you give it a job. Each edge can be set to:
  - volume
  - brightness
  - seek video (arrow keys)
  - next/previous track
  - zoom (Ctrl + scroll)
  - switch tabs
  - any key combination you record
- **Works with any precision touchpad.** It reads the touchpad's real size, so a swipe feels the same on a small pad as on a large one.
- **Leaves normal pointing alone.** While you slide along an edge, the pointer stays still. If your finger heads into the middle of the pad instead, the pointer catches up with no lost movement. Clicks, taps and two-finger gestures aren't affected.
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

## Using it

Open touchi from the Start menu, or run `touchi.exe`. It sits in the notification area:
- Click its icon for settings.
- Right-click it to turn edge gestures off or quit.

The first time it runs, it opens the settings window. Running it a second time opens the settings of the copy that's already running.

The settings window has four pages:

- **Edges.** Shows a live picture of your touchpad, with your fingers on it. Click an edge, or pick it from the tabs, and choose its action. Each edge also has these settings:
  - **Zone width:** how far in from the edge a swipe may start.
  - **Change for a full-length swipe** (volume and brightness): how much one swipe along the whole edge changes the level.
  - **Slide distance per step** (other actions): how far you slide for each key press.
  - **Reverse direction.**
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

Settings are saved as they change, to `%APPDATA%\touchi\settings.ini`. If a `settings.ini` sits next to the `.exe`, that one is used instead, which makes the app portable. The file is plain text with comments, and it's safe to edit by hand while the app is closed.

### Command line

| Option | What it does |
| --- | --- |
| `--background` | Start in the tray without opening any window (what "Start with Windows" uses). |
| `--settings` | Open the settings window. |
| `--page edges\|popup\|general\|about` | Open the settings window on that page. |
| `--quit` | Close the copy that's running, even one running as administrator (the installer uses this before upgrading). |
| `--uninstall` | Close the running copy and turn off "Start with Windows" for this copy (the uninstaller uses this). |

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

The build produces three programs in `build/`:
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
2. Tag the commit and push the tag: `git tag v0.3.0`, then `git push origin v0.3.0`.
3. The GitHub Actions workflow in `.github/workflows/release.yml` builds everything and runs the unit tests. It then tests the installer it built with `installer/test-installer.ps1`, which installs, upgrades while touchi runs, uninstalls, and checks each step.
4. Only if all of that passes does it publish the release, with the installer, the portable zip and `SHA256SUMS.txt`.

Running the workflow by hand from the Actions tab builds and tests the same files without releasing anything. The files are attached to the run.

To test an installer on your own machine, run `pwsh installer/test-installer.ps1 build/dist/touchi-setup-<version>.exe`. It closes a running touchi and won't run if touchi is already installed. It leaves your settings alone.

## touchi-diag

`touchi-diag` helps when something doesn't work, and it draws the images in this README.

| Command | What it does |
| --- | --- |
| `touchi-diag` | Lists touchpads (size, resolution, how they report fingers), displays and audio. |
| `touchi-diag live [seconds]` | Prints each finger and every gesture as you touch the pad. |
| `touchi-diag osd <kind> [value] [style] [position] [theme] [size%]` | Shows the popup, e.g. `touchi-diag osd volume 40 vertical right dark`. |
| `touchi-diag popups <file.png>` | Draws every popup style into one image. |
| `touchi-diag installer-art <dir>` | Draws the installer's artwork (the release build does this itself). |
| `touchi-diag ui <prefix> [steps…]` | Builds the settings window offscreen with test hooks (nothing is shown or saved), runs scripted clicks and keys, and saves snapshots. `shot:<name>` waits for animations to finish; `frame:<name>` doesn't. |
| `touchi-diag icon <file.ico>` | Writes the app icon (`res/app.ico` was made this way). |
| `touchi-diag task-test` | Checks that Windows accepts the sign-in task, using a throwaway copy that is deleted again. |

## How it works

- **Reading the touchpad.** It reads the touchpad through Windows raw input, using the HID digitizer reports. It handles both "parallel" and "hybrid" report modes, takes the pad's physical size from the HID descriptor, and skips contacts the touchpad flags as palms.
- **The gesture engine** is in `src/core/`. It's plain C++ with no Windows headers. A finger that lands in an edge zone is a *candidate*. It becomes a gesture once it has moved 3 mm, mostly along the edge. If it heads inward it's handed back as a pointer move. A second finger, a click or a lift ends things cleanly. The unit tests cover these cases.
- **Holding the pointer still.** A low-level mouse hook holds the pointer while a finger is a candidate. If the touch turns out to be ordinary pointing, the held movement is replayed.
- **Threads.** Input, the gesture engine and the hook run on their own high-priority thread. Actions run on a worker thread, because brightness calls can take tens of milliseconds. The UI thread only draws.
- **The actions:**
  - Volume uses Core Audio.
  - Brightness uses WMI for the built-in panel and DDC/CI for external monitors.
  - Keys and zoom use `SendInput`.
- **Drawing.** The settings window and the popup are drawn with Direct2D and DirectWrite. They share one popup renderer, so the preview shows exactly what you'll get.

```
src/core/     gesture engine and settings file (portable)
src/win/      Windows: touchpad input, actions, popup, tray, settings window
src/win/ui/   the small Direct2D widget set the settings window is built from
tests/        unit tests for src/core
res/          icon, manifest and version details
installer/    the Inno Setup script for touchi-setup.exe
docs/         README images, drawn by touchi-diag
.github/      the release workflow
```

## Known limits

- **Only precision touchpads.** Touchpads that use older vendor drivers don't report fingers to Windows, so the app can't read them.
- **Admin apps.** Without admin mode, gestures that press keys don't reach apps running as administrator. Volume and brightness work everywhere.
- **Screen readers.** The settings window is drawn by the app itself, so screen readers can't read it. Keyboard navigation does work. The settings file is a plain-text alternative.
- **Windows only.** The gesture engine is portable, but there's no macOS or Linux version yet.

## License

MIT. See [LICENSE](LICENSE).
