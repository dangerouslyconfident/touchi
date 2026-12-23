#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace touchi {

enum class Edge : int { Left, Right, Top, Bottom };
inline constexpr int kEdgeCount = 4;
inline constexpr std::array<Edge, kEdgeCount> kAllEdges{Edge::Left, Edge::Right, Edge::Top,
                                                        Edge::Bottom};

// Left and right edges run vertically: their gestures slide up and down.
constexpr bool runsVertically(Edge e) { return e == Edge::Left || e == Edge::Right; }

// New actions go at the end: the file names actions by id, but code indexes
// tables by these values.
enum class Action : int {
  None, Volume, Brightness, Seek, Tracks, Zoom, Tabs, Keys,
  Scroll,    // scrolls the window under the pointer, following the finger
  Desktops,  // next / previous virtual desktop
  Apps,      // the app switcher (Alt+Tab), held open while the finger is down
  AppVolume, // the volume of the app in front only (Windows; the system volume on Linux)
};
inline constexpr int kActionCount = 12;

// Continuous actions turn finger travel into a 0-100% level. Scroll follows
// the finger smoothly. The rest fire one step (a key press, a scroll notch)
// per EdgeSettings::stepMm of travel.
constexpr bool isContinuous(Action a) {
  return a == Action::Volume || a == Action::Brightness || a == Action::AppVolume;
}
constexpr bool isSmooth(Action a) { return a == Action::Scroll; }
constexpr bool isStepped(Action a) {
  return a != Action::None && !isContinuous(a) && !isSmooth(a);
}

const char* edgeId(Edge e);       // "left", as written in the settings file
const char* edgeName(Edge e);     // "Left edge"
const char* actionId(Action a);   // "volume"
const char* actionName(Action a); // "Volume"
bool parseAction(std::string_view id, Action& out);
double defaultStepMm(Action a);

// Light or dark. Auto follows Windows for the app, and the app for the popup.
enum class Appearance : int { Auto, Light, Dark };

// How the popup that follows a swipe looks.
enum class PopupStyle : int {
  Bar,       // a wide pill: icon, level bar, number
  Vertical,  // a tall slider, like a phone's
  Tile,      // a square with a large icon
  Minimal,   // just a thin bar
};
inline constexpr int kPopupStyleCount = 4;

// Where on the screen the popup sits, as a 3 x 3 grid read row by row.
enum class PopupPosition : int {
  TopLeft, Top, TopRight,
  Left, Center, Right,
  BottomLeft, Bottom, BottomRight,
};
inline constexpr int kPopupPositionCount = 9;

const char* appearanceId(Appearance a);
const char* popupStyleId(PopupStyle s);
const char* popupStyleName(PopupStyle s);
const char* popupPositionId(PopupPosition p);
// The side of the screen matching a touchpad edge, for PopupSettings::followEdge.
PopupPosition positionForEdge(Edge e);

// Limits shared by the file parser and the settings window.
inline constexpr double kMinZoneMm = 3, kMaxZoneMm = 20;
inline constexpr double kMinSwipePercent = 25, kMaxSwipePercent = 300;
inline constexpr double kMinStepMm = 2, kMaxStepMm = 30;
inline constexpr double kMinPopupSize = 60, kMaxPopupSize = 160;
inline constexpr double kMinPopupOpacity = 30, kMaxPopupOpacity = 100;
inline constexpr double kMinPopupSeconds = 0.5, kMaxPopupSeconds = 5;
inline constexpr double kMinTypingGuard = 0, kMaxTypingGuard = 2;
inline constexpr size_t kMaxAppProfiles = 64;

struct EdgeSettings {
  Action action = Action::None;
  double zoneMm = 8;              // how far in from the edge a gesture may start
  double fullSwipePercent = 100;  // continuous: level change for a swipe along the whole edge
  double stepMm = 6;              // stepped: finger travel per step; scroll: per wheel notch
  bool invert = false;            // swap the increase / decrease directions
  std::string keyForward;         // Keys action: sent when sliding up or right, e.g. "Ctrl+Tab"
  std::string keyBackward;        // Keys action: sent when sliding down or left
  // Slow swipes make fine changes and fast ones big changes, like pointer acceleration.
  bool speedSensitive = false;

  bool operator==(const EdgeSettings&) const = default;
};
using EdgeSet = std::array<EdgeSettings, kEdgeCount>;

// Different edge actions while a particular app is in front. Windows only:
// Linux has no general way to tell which app that is. A profile sets every
// edge, starting from a copy of the main ones.
struct AppProfile {
  std::string exe;   // program file name, lower case, e.g. "chrome.exe"
  std::string name;  // shown in the settings window, e.g. "Google Chrome"
  EdgeSet edges{};

  EdgeSettings& edge(Edge e) { return edges[static_cast<int>(e)]; }
  const EdgeSettings& edge(Edge e) const { return edges[static_cast<int>(e)]; }
  bool operator==(const AppProfile&) const = default;
};

struct PopupSettings {
  bool show = true;
  PopupStyle style = PopupStyle::Bar;
  PopupPosition position = PopupPosition::Bottom;
  bool followEdge = false;       // show it on the side of the screen matching the edge used
  double sizePercent = 100;
  double opacityPercent = 100;   // of the background; text and bar stay solid
  double hideAfterSeconds = 1.2;
  Appearance theme = Appearance::Auto;
  bool systemAccent = true;      // use the Windows accent colour...
  uint32_t accent = 0x0078D4;    // ...or this one, 0xRRGGBB
  bool showValue = true;         // the number next to the bar

  bool operator==(const PopupSettings&) const = default;
};

struct Settings {
  bool enabled = true;
  Appearance theme = Appearance::Auto;  // of the settings window and tray menu
  bool runAsAdmin = false;              // so key presses reach apps running as administrator
  // Palm rejection: swipes that start this soon after a key press are ignored. 0 = off.
  double typingGuardSeconds = 0.5;
  PopupSettings popup;
  EdgeSet edges{};
  std::vector<AppProfile> apps;  // per-app edge actions, see AppProfile

  EdgeSettings& edge(Edge e) { return edges[static_cast<int>(e)]; }
  const EdgeSettings& edge(Edge e) const { return edges[static_cast<int>(e)]; }

  // The profile for a program, by file name or full path, ignoring case; or nullptr.
  const AppProfile* findApp(std::string_view exe) const;
  AppProfile* findApp(std::string_view exe);
  // The edges `exe` uses: its profile's, or the main ones.
  const EdgeSet& edgesFor(std::string_view exe) const;

  bool operator==(const Settings&) const = default;
  static Settings defaults();
};

// "C:\Program Files\App\App.EXE" -> "app.exe"
std::string exeKey(std::string_view pathOrName);

std::string serializeSettings(const Settings& s);
// Starts from the defaults and applies whatever the text sets; bad lines are skipped.
Settings parseSettings(std::string_view text);
// False if the file does not exist or cannot be read; `out` is left untouched then.
bool loadSettings(const std::filesystem::path& file, Settings& out);
bool saveSettings(const std::filesystem::path& file, const Settings& s);

}  // namespace touchi
