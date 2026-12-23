#include "core/settings.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

namespace touchi {
namespace {

struct ActionInfo {
  Action action;
  const char* id;
  const char* name;
  double stepMm;
};

constexpr ActionInfo kActions[kActionCount] = {
    {Action::None, "none", "Nothing", 6},
    {Action::Volume, "volume", "Volume", 6},
    {Action::Brightness, "brightness", "Brightness", 6},
    {Action::Seek, "seek", "Skip through video", 6},
    {Action::Tracks, "tracks", "Next / previous track", 20},
    {Action::Zoom, "zoom", "Zoom in / out", 8},
    {Action::Tabs, "tabs", "Switch tabs", 15},
    {Action::Keys, "keys", "Custom keys", 10},
    {Action::Scroll, "scroll", "Scroll", 5},
    {Action::Desktops, "desktops", "Switch desktops", 25},
    {Action::Apps, "apps", "Switch apps", 12},
    {Action::AppVolume, "app_volume", "Volume of the app in front", 6},
};
static_assert([] {
  for (int i = 0; i < kActionCount; ++i)
    if (static_cast<int>(kActions[i].action) != i) return false;
  return true;
}(), "kActions must follow the order of Action");

constexpr const char* kEdgeIds[kEdgeCount] = {"left", "right", "top", "bottom"};
constexpr const char* kAppearanceIds[3] = {"auto", "light", "dark"};
constexpr const char* kPopupStyleIds[kPopupStyleCount] = {"bar", "vertical", "tile", "minimal"};
constexpr const char* kPopupStyleNames[kPopupStyleCount] = {"Bar", "Vertical", "Tile", "Minimal"};
constexpr const char* kPopupPositionIds[kPopupPositionCount] = {
    "top_left", "top", "top_right", "left", "center", "right", "bottom_left", "bottom", "bottom_right"};
constexpr const char* kEdgeNames[kEdgeCount] = {"Left edge", "Right edge", "Top edge",
                                                "Bottom edge"};
constexpr std::string_view kAppPrefix = "app:";

std::string_view trim(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}

bool iequals(std::string_view a, std::string_view b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
           return std::tolower(static_cast<unsigned char>(x)) ==
                  std::tolower(static_cast<unsigned char>(y));
         });
}

bool parseBool(std::string_view v, bool& out) {
  for (const char* t : {"true", "yes", "on", "1"})
    if (iequals(v, t)) return out = true, true;
  for (const char* f : {"false", "no", "off", "0"})
    if (iequals(v, f)) return out = false, true;
  return false;
}

bool parseNumber(std::string_view v, double lo, double hi, double& out) {
  std::string text(v);
  char* end = nullptr;
  double d = std::strtod(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0' || !std::isfinite(d)) return false;
  out = std::clamp(d, lo, hi);
  return true;
}

// Finds `v` in a table of ids, case-insensitively.
template <typename Enum, size_t N>
bool parseId(std::string_view v, const char* const (&ids)[N], Enum& out) {
  for (size_t i = 0; i < N; ++i) {
    if (iequals(v, ids[i])) {
      out = static_cast<Enum>(i);
      return true;
    }
  }
  return false;
}

// "#RRGGBB" or "RRGGBB".
bool parseColor(std::string_view v, uint32_t& out) {
  if (!v.empty() && v.front() == '#') v.remove_prefix(1);
  if (v.size() != 6) return false;
  uint32_t value = 0;
  for (char c : v) {
    int digit;
    if (c >= '0' && c <= '9') digit = c - '0';
    else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
    else return false;
    value = value << 4 | static_cast<uint32_t>(digit);
  }
  out = value;
  return true;
}

std::string formatColor(uint32_t rgb) {
  char buf[8];
  std::snprintf(buf, sizeof buf, "#%06X", static_cast<unsigned>(rgb & 0xFFFFFF));
  return buf;
}

const char* boolText(bool b) { return b ? "true" : "false"; }

std::string formatNumber(double v) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%g", v);
  return buf;
}

// Names can't hold line breaks: the file is one setting per line.
std::string oneLine(std::string_view s) {
  std::string out(s);
  std::replace_if(out.begin(), out.end(), [](char c) { return c == '\r' || c == '\n'; }, ' ');
  return std::string(trim(out));
}

void applyEdgeKey(EdgeSettings& e, std::string_view key, std::string_view value) {
  if (key == "action") {
    parseAction(value, e.action);
  } else if (key == "zone_mm") {
    parseNumber(value, kMinZoneMm, kMaxZoneMm, e.zoneMm);
  } else if (key == "full_swipe_percent") {
    parseNumber(value, kMinSwipePercent, kMaxSwipePercent, e.fullSwipePercent);
  } else if (key == "step_mm") {
    parseNumber(value, kMinStepMm, kMaxStepMm, e.stepMm);
  } else if (key == "invert") {
    parseBool(value, e.invert);
  } else if (key == "speed_sensitive") {
    parseBool(value, e.speedSensitive);
  } else if (key == "key_forward") {
    e.keyForward = std::string(value);
  } else if (key == "key_backward") {
    e.keyBackward = std::string(value);
  }
}

void writeEdgeKeys(std::ostringstream& out, const EdgeSettings& e, const std::string& prefix) {
  out << prefix << "action = " << actionId(e.action) << "\n";
  out << prefix << "zone_mm = " << formatNumber(e.zoneMm) << "\n";
  out << prefix << "full_swipe_percent = " << formatNumber(e.fullSwipePercent) << "\n";
  out << prefix << "step_mm = " << formatNumber(e.stepMm) << "\n";
  out << prefix << "invert = " << boolText(e.invert) << "\n";
  out << prefix << "speed_sensitive = " << boolText(e.speedSensitive) << "\n";
  out << prefix << "key_forward = " << e.keyForward << "\n";
  out << prefix << "key_backward = " << e.keyBackward << "\n";
}

void applyGeneralKey(Settings& s, std::string_view key, std::string_view value) {
  if (key == "enabled") parseBool(value, s.enabled);
  else if (key == "theme") parseId(value, kAppearanceIds, s.theme);
  else if (key == "run_as_admin") parseBool(value, s.runAsAdmin);
  else if (key == "ignore_after_typing_seconds")
    parseNumber(value, kMinTypingGuard, kMaxTypingGuard, s.typingGuardSeconds);
  else if (key == "show_osd") parseBool(value, s.popup.show);  // before [popup] existed
}

void applyPopupKey(PopupSettings& p, std::string_view key, std::string_view value) {
  if (key == "show") {
    parseBool(value, p.show);
  } else if (key == "style") {
    parseId(value, kPopupStyleIds, p.style);
  } else if (key == "position") {
    parseId(value, kPopupPositionIds, p.position);
  } else if (key == "follow_edge") {
    parseBool(value, p.followEdge);
  } else if (key == "size_percent") {
    parseNumber(value, kMinPopupSize, kMaxPopupSize, p.sizePercent);
  } else if (key == "opacity_percent") {
    parseNumber(value, kMinPopupOpacity, kMaxPopupOpacity, p.opacityPercent);
  } else if (key == "hide_after_seconds") {
    parseNumber(value, kMinPopupSeconds, kMaxPopupSeconds, p.hideAfterSeconds);
  } else if (key == "theme") {
    parseId(value, kAppearanceIds, p.theme);
  } else if (key == "accent") {
    if (iequals(value, "system")) p.systemAccent = true;
    else if (parseColor(value, p.accent)) p.systemAccent = false;
  } else if (key == "show_value") {
    parseBool(value, p.showValue);
  }
}

// An app section's lines, kept until the whole file is read: a profile starts
// from the main edges, which may come later in a hand-edited file.
struct PendingApp {
  std::string exe;
  std::vector<std::pair<std::string, std::string>> lines;
};

void applyAppKey(AppProfile& app, std::string_view key, std::string_view value) {
  if (key == "name") {
    app.name = oneLine(value);
    return;
  }
  const size_t dot = key.find('.');
  if (dot == std::string_view::npos) return;
  const std::string_view edgeName = key.substr(0, dot);
  for (Edge e : kAllEdges)
    if (iequals(edgeName, edgeId(e))) applyEdgeKey(app.edge(e), key.substr(dot + 1), value);
}

}  // namespace

const char* appearanceId(Appearance a) { return kAppearanceIds[static_cast<int>(a)]; }
const char* popupStyleId(PopupStyle s) { return kPopupStyleIds[static_cast<int>(s)]; }
const char* popupStyleName(PopupStyle s) { return kPopupStyleNames[static_cast<int>(s)]; }
const char* popupPositionId(PopupPosition p) { return kPopupPositionIds[static_cast<int>(p)]; }

PopupPosition positionForEdge(Edge e) {
  switch (e) {
    case Edge::Left: return PopupPosition::Left;
    case Edge::Right: return PopupPosition::Right;
    case Edge::Top: return PopupPosition::Top;
    case Edge::Bottom: return PopupPosition::Bottom;
  }
  return PopupPosition::Bottom;
}

const char* edgeId(Edge e) { return kEdgeIds[static_cast<int>(e)]; }
const char* edgeName(Edge e) { return kEdgeNames[static_cast<int>(e)]; }
const char* actionId(Action a) { return kActions[static_cast<int>(a)].id; }
const char* actionName(Action a) { return kActions[static_cast<int>(a)].name; }
double defaultStepMm(Action a) { return kActions[static_cast<int>(a)].stepMm; }

bool parseAction(std::string_view id, Action& out) {
  for (const ActionInfo& info : kActions) {
    if (iequals(id, info.id)) {
      out = info.action;
      return true;
    }
  }
  return false;
}

std::string exeKey(std::string_view pathOrName) {
  const size_t slash = pathOrName.find_last_of("\\/");
  if (slash != std::string_view::npos) pathOrName.remove_prefix(slash + 1);
  std::string key(trim(pathOrName));
  for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return key;
}

const AppProfile* Settings::findApp(std::string_view exe) const {
  if (apps.empty() || exe.empty()) return nullptr;
  const std::string key = exeKey(exe);
  for (const AppProfile& app : apps)
    if (app.exe == key) return &app;
  return nullptr;
}

AppProfile* Settings::findApp(std::string_view exe) {
  return const_cast<AppProfile*>(static_cast<const Settings*>(this)->findApp(exe));
}

const EdgeSet& Settings::edgesFor(std::string_view exe) const {
  const AppProfile* app = findApp(exe);
  return app ? app->edges : edges;
}

Settings Settings::defaults() {
  Settings s;
  s.edge(Edge::Left) = {Action::Brightness, 8, 100, 6, false, "", ""};
  s.edge(Edge::Right) = {Action::Volume, 8, 100, 6, false, "", ""};
  s.edge(Edge::Top) = {Action::Seek, 6, 100, 6, false, "", ""};
  s.edge(Edge::Bottom) = {Action::None, 6, 100, 6, false, "", ""};
  return s;
}

std::string serializeSettings(const Settings& s) {
  std::ostringstream out;
  out << "# touchi settings. touchi notices when this file changes and applies it,\n"
         "# so hand edits work while it runs.\n"
         "#\n"
         "# theme: auto (follow Windows), light, dark\n"
         "# ignore_after_typing_seconds: swipes starting this soon after typing are\n"
         "#   ignored, so a palm resting on the touchpad doesn't trigger them (0 = off)\n"
         "# action: none, volume, brightness, seek, tracks, zoom, tabs, keys, scroll,\n"
         "#   desktops, apps, app_volume\n"
         "# zone_mm: how far in from the edge a swipe may start\n"
         "# full_swipe_percent: volume/brightness change for a swipe along the whole edge\n"
         "# step_mm: finger travel per step for the other actions (scroll: per wheel notch)\n"
         "# speed_sensitive: slow swipes make small changes, fast swipes big ones\n"
         "# key_forward / key_backward: keys for action = keys, e.g. Ctrl+Shift+Tab\n"
         "# popup style: bar, vertical, tile, minimal\n"
         "# popup position: top_left, top, top_right, left, center, right,\n"
         "#                 bottom_left, bottom, bottom_right\n"
         "# popup accent: system or a colour like #3A7BD5\n"
         "# [app: name.exe] sections (Windows): the edges to use while that program is in\n"
         "#   front, written as <edge>.<setting>, e.g. top.action = tabs\n\n";
  out << "[general]\n";
  out << "enabled = " << boolText(s.enabled) << "\n";
  out << "theme = " << appearanceId(s.theme) << "\n";
  out << "run_as_admin = " << boolText(s.runAsAdmin) << "\n";
  out << "ignore_after_typing_seconds = " << formatNumber(s.typingGuardSeconds) << "\n";

  const PopupSettings& p = s.popup;
  out << "\n[popup]\n";
  out << "show = " << boolText(p.show) << "\n";
  out << "style = " << popupStyleId(p.style) << "\n";
  out << "position = " << popupPositionId(p.position) << "\n";
  out << "follow_edge = " << boolText(p.followEdge) << "\n";
  out << "size_percent = " << formatNumber(p.sizePercent) << "\n";
  out << "opacity_percent = " << formatNumber(p.opacityPercent) << "\n";
  out << "hide_after_seconds = " << formatNumber(p.hideAfterSeconds) << "\n";
  out << "theme = " << appearanceId(p.theme) << "\n";
  out << "accent = " << (p.systemAccent ? std::string("system") : formatColor(p.accent)) << "\n";
  out << "show_value = " << boolText(p.showValue) << "\n";

  for (Edge edge : kAllEdges) {
    out << "\n[" << edgeId(edge) << "]\n";
    writeEdgeKeys(out, s.edge(edge), "");
  }
  for (const AppProfile& app : s.apps) {
    if (app.exe.empty()) continue;
    out << "\n[app: " << oneLine(app.exe) << "]\n";
    out << "name = " << oneLine(app.name) << "\n";
    for (Edge edge : kAllEdges) writeEdgeKeys(out, app.edge(edge), std::string(edgeId(edge)) + ".");
  }
  return out.str();
}

Settings parseSettings(std::string_view text) {
  Settings s = Settings::defaults();
  enum class Section { Unknown, General, Popup, Edge, App } section = Section::Unknown;
  Edge edge = Edge::Left;
  std::vector<PendingApp> apps;
  size_t currentApp = 0;

  while (!text.empty()) {
    size_t eol = text.find('\n');
    std::string_view line = trim(text.substr(0, eol));
    text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);

    if (line.empty() || line.front() == '#' || line.front() == ';') continue;
    if (line.front() == '[' && line.back() == ']') {
      std::string_view name = trim(line.substr(1, line.size() - 2));
      section = Section::Unknown;
      if (iequals(name, "general")) section = Section::General;
      if (iequals(name, "popup")) section = Section::Popup;
      for (Edge e : kAllEdges) {
        if (iequals(name, edgeId(e))) {
          section = Section::Edge;
          edge = e;
        }
      }
      if (name.size() > kAppPrefix.size() && iequals(name.substr(0, kAppPrefix.size()), kAppPrefix)) {
        const std::string exe = exeKey(name.substr(kAppPrefix.size()));
        if (!exe.empty()) {
          auto it = std::find_if(apps.begin(), apps.end(),
                                 [&](const PendingApp& a) { return a.exe == exe; });
          if (it == apps.end() && apps.size() < kMaxAppProfiles) {
            apps.push_back({exe, {}});
            it = apps.end() - 1;
          }
          if (it != apps.end()) {
            currentApp = static_cast<size_t>(it - apps.begin());
            section = Section::App;
          }
        }
      }
      continue;
    }
    size_t eq = line.find('=');
    if (eq == std::string_view::npos) continue;
    std::string_view key = trim(line.substr(0, eq));
    std::string_view value = trim(line.substr(eq + 1));

    switch (section) {
      case Section::General: applyGeneralKey(s, key, value); break;
      case Section::Popup: applyPopupKey(s.popup, key, value); break;
      case Section::Edge: applyEdgeKey(s.edge(edge), key, value); break;
      case Section::App: apps[currentApp].lines.emplace_back(key, value); break;
      case Section::Unknown: break;
    }
  }

  for (const PendingApp& pending : apps) {
    AppProfile app;
    app.exe = pending.exe;
    app.edges = s.edges;  // whatever the section leaves out is as on the main edges
    for (const auto& [key, value] : pending.lines) applyAppKey(app, key, value);
    if (app.name.empty()) app.name = app.exe;
    s.apps.push_back(std::move(app));
  }
  return s;
}

bool loadSettings(const std::filesystem::path& file, Settings& out) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return false;
  std::ostringstream buf;
  buf << in.rdbuf();
  if (in.bad()) return false;
  out = parseSettings(buf.str());
  return true;
}

bool saveSettings(const std::filesystem::path& file, const Settings& s) {
  std::error_code ec;
  if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
  std::filesystem::path tmp = file;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << serializeSettings(s);
    if (!out.flush()) return false;
  }
  std::filesystem::rename(tmp, file, ec);  // replaces the old file in one step
  if (ec) {
    std::filesystem::remove(tmp, ec);
    return false;
  }
  return true;
}

}  // namespace touchi
