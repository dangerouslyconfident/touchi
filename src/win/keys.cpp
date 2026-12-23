#include "win/keys.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace touchi {
namespace {

struct NamedKey {
  UINT vk;
  const char* name;
};

constexpr NamedKey kNamedKeys[] = {
    {VK_BACK, "Backspace"},
    {VK_TAB, "Tab"},
    {VK_RETURN, "Enter"},
    {VK_PAUSE, "Pause"},
    {VK_CAPITAL, "CapsLock"},
    {VK_ESCAPE, "Esc"},
    {VK_SPACE, "Space"},
    {VK_PRIOR, "PageUp"},
    {VK_NEXT, "PageDown"},
    {VK_END, "End"},
    {VK_HOME, "Home"},
    {VK_LEFT, "Left"},
    {VK_UP, "Up"},
    {VK_RIGHT, "Right"},
    {VK_DOWN, "Down"},
    {VK_SNAPSHOT, "PrintScreen"},
    {VK_INSERT, "Insert"},
    {VK_DELETE, "Delete"},
    {VK_APPS, "Menu"},
    {VK_MULTIPLY, "NumMultiply"},
    {VK_ADD, "NumPlus"},
    {VK_SUBTRACT, "NumMinus"},
    {VK_DECIMAL, "NumDecimal"},
    {VK_DIVIDE, "NumDivide"},
    {VK_NUMLOCK, "NumLock"},
    {VK_SCROLL, "ScrollLock"},
    {VK_BROWSER_BACK, "BrowserBack"},
    {VK_BROWSER_FORWARD, "BrowserForward"},
    {VK_BROWSER_REFRESH, "BrowserRefresh"},
    {VK_BROWSER_HOME, "BrowserHome"},
    {VK_VOLUME_MUTE, "VolumeMute"},
    {VK_VOLUME_DOWN, "VolumeDown"},
    {VK_VOLUME_UP, "VolumeUp"},
    {VK_MEDIA_NEXT_TRACK, "MediaNext"},
    {VK_MEDIA_PREV_TRACK, "MediaPrev"},
    {VK_MEDIA_STOP, "MediaStop"},
    {VK_MEDIA_PLAY_PAUSE, "MediaPlayPause"},
    {VK_OEM_1, "Semicolon"},
    {VK_OEM_PLUS, "Plus"},
    {VK_OEM_COMMA, "Comma"},
    {VK_OEM_MINUS, "Minus"},
    {VK_OEM_PERIOD, "Period"},
    {VK_OEM_2, "Slash"},
    {VK_OEM_3, "Backquote"},
    {VK_OEM_4, "LBracket"},
    {VK_OEM_5, "Backslash"},
    {VK_OEM_6, "RBracket"},
    {VK_OEM_7, "Quote"},
};

bool iequals(std::string_view a, std::string_view b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
           return std::tolower(static_cast<unsigned char>(x)) ==
                  std::tolower(static_cast<unsigned char>(y));
         });
}

std::string_view trim(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}

bool parseKeyName(std::string_view name, UINT& vk) {
  if (name.size() == 1) {
    char c = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return vk = c, true;
  }
  for (const NamedKey& k : kNamedKeys)
    if (iequals(name, k.name)) return vk = k.vk, true;
  if (name.size() >= 2 && (name[0] == 'F' || name[0] == 'f')) {
    int n = std::atoi(std::string(name.substr(1)).c_str());
    if (n >= 1 && n <= 24 && std::to_string(n) == name.substr(1)) return vk = VK_F1 + n - 1, true;
  }
  if (name.size() == 4 && iequals(name.substr(0, 3), "num") &&
      std::isdigit(static_cast<unsigned char>(name[3])))
    return vk = VK_NUMPAD0 + (name[3] - '0'), true;
  if (name.size() > 2 && iequals(name.substr(0, 2), "vk")) {  // escape hatch: VK123
    int n = std::atoi(std::string(name.substr(2)).c_str());
    if (n > 0 && n < 255) return vk = static_cast<UINT>(n), true;
  }
  return false;
}

std::string keyName(UINT vk) {
  if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, char(vk));
  if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
  if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Num" + std::to_string(vk - VK_NUMPAD0);
  for (const NamedKey& k : kNamedKeys)
    if (k.vk == vk) return k.name;
  return "VK" + std::to_string(vk);
}

bool isExtendedKey(UINT vk) {
  switch (vk) {
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
    case VK_PRIOR: case VK_NEXT: case VK_HOME: case VK_END:
    case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK:
    case VK_RCONTROL: case VK_RMENU: case VK_LWIN: case VK_RWIN: case VK_APPS:
    case VK_SNAPSHOT:
      return true;
    default:
      return (vk >= VK_BROWSER_BACK && vk <= VK_LAUNCH_APP2);  // media / browser keys
  }
}

INPUT keyInput(UINT vk, bool up) {
  INPUT in{};
  in.type = INPUT_KEYBOARD;
  in.ki.wVk = static_cast<WORD>(vk);
  in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
  in.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (isExtendedKey(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
  return in;
}

}  // namespace

bool isModifierKey(UINT vk) {
  switch (vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_LWIN: case VK_RWIN:
      return true;
    default:
      return false;
  }
}

bool parseKeyCombo(std::string_view text, KeyCombo& out) {
  KeyCombo combo;
  text = trim(text);
  if (text.empty()) return false;
  while (!text.empty()) {
    size_t plus = text.find('+');
    std::string_view part = trim(text.substr(0, plus));
    text = plus == std::string_view::npos ? std::string_view{} : text.substr(plus + 1);
    if (iequals(part, "ctrl") || iequals(part, "control")) {
      combo.ctrl = true;
    } else if (iequals(part, "shift")) {
      combo.shift = true;
    } else if (iequals(part, "alt")) {
      combo.alt = true;
    } else if (iequals(part, "win")) {
      combo.win = true;
    } else {
      if (combo.vk != 0 || !parseKeyName(part, combo.vk)) return false;
    }
  }
  if (!combo.valid()) return false;
  out = combo;
  return true;
}

std::string formatKeyCombo(const KeyCombo& c) {
  if (!c.valid()) return {};
  std::string s;
  if (c.ctrl) s += "Ctrl+";
  if (c.shift) s += "Shift+";
  if (c.alt) s += "Alt+";
  if (c.win) s += "Win+";
  return s + keyName(c.vk);
}

void sendKeyCombo(const KeyCombo& c, int repeat) {
  if (!c.valid() || repeat <= 0) return;
  std::vector<INPUT> inputs;
  const UINT mods[] = {c.ctrl ? VK_CONTROL : 0u, c.shift ? VK_SHIFT : 0u, c.alt ? VK_MENU : 0u,
                       c.win ? VK_LWIN : 0u};
  for (UINT m : mods)
    if (m) inputs.push_back(keyInput(m, false));
  for (int i = 0; i < repeat; ++i) {
    inputs.push_back(keyInput(c.vk, false));
    inputs.push_back(keyInput(c.vk, true));
  }
  for (int i = 3; i >= 0; --i)
    if (mods[i]) inputs.push_back(keyInput(mods[i], true));
  SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
}

void sendCtrlWheel(int notches) {
  if (notches == 0) return;
  std::vector<INPUT> inputs;
  inputs.push_back(keyInput(VK_CONTROL, false));
  for (int i = 0; i < std::abs(notches); ++i) {
    INPUT wheel{};
    wheel.type = INPUT_MOUSE;
    wheel.mi.dwFlags = MOUSEEVENTF_WHEEL;
    wheel.mi.mouseData = static_cast<DWORD>(notches > 0 ? WHEEL_DELTA : -WHEEL_DELTA);
    inputs.push_back(wheel);
  }
  inputs.push_back(keyInput(VK_CONTROL, true));
  SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
}

void sendKey(UINT vk, bool up) {
  INPUT in = keyInput(vk, up);
  SendInput(1, &in, sizeof in);
}

void sendWheel(int delta, bool horizontal) {
  if (delta == 0) return;
  INPUT in{};
  in.type = INPUT_MOUSE;
  in.mi.dwFlags = horizontal ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
  in.mi.mouseData = static_cast<DWORD>(delta);
  SendInput(1, &in, sizeof in);
}

}  // namespace touchi
