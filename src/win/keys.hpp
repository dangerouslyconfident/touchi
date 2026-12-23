#pragma once

#include <windows.h>

#include <string>
#include <string_view>

namespace touchi {

// A key plus modifiers, written like "Ctrl+Shift+Tab" in the settings file.
struct KeyCombo {
  UINT vk = 0;
  bool ctrl = false;
  bool shift = false;
  bool alt = false;
  bool win = false;

  bool valid() const { return vk != 0; }
};

bool parseKeyCombo(std::string_view text, KeyCombo& out);
std::string formatKeyCombo(const KeyCombo& combo);
bool isModifierKey(UINT vk);

// Presses and releases the combo in the foreground app.
void sendKeyCombo(const KeyCombo& combo, int repeat = 1);
// Ctrl + mouse wheel: zooms in browsers, Office, Explorer, image viewers...
void sendCtrlWheel(int notches);
// Presses or releases one key by itself, e.g. to hold Alt across several Tabs.
void sendKey(UINT vk, bool up);
// Scrolls the window under the pointer. 120 is one notch; less scrolls smoothly
// in apps that support it, as precision touchpads do.
void sendWheel(int delta, bool horizontal);

}  // namespace touchi
