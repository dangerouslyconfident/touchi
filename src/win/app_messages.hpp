#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "core/gesture.hpp"

namespace touchi {

// Messages posted to the UI thread's main window. When LPARAM carries a
// pointer, the receiver owns the object and deletes it.
inline constexpr UINT WM_TOUCHI_PADINFO = WM_APP + 1;       // PadInfo*
inline constexpr UINT WM_TOUCHI_LIVE = WM_APP + 2;          // LiveFrame*
inline constexpr UINT WM_TOUCHI_OSD = WM_APP + 3;           // popup news: ActionWorker::takeOsd
inline constexpr UINT WM_TOUCHI_SHOWSETTINGS = WM_APP + 4;  // sent by a second launch
inline constexpr UINT WM_TOUCHI_TRAY = WM_APP + 5;          // tray icon callback
inline constexpr UINT WM_TOUCHI_QUIT = WM_APP + 6;          // sent by "touchi --quit" (the installer)
inline constexpr UINT WM_TOUCHI_FILECHANGED = WM_APP + 7;   // something in the settings folder changed
inline constexpr UINT WM_TOUCHI_SETENABLED = WM_APP + 8;    // "touchi --enable": WPARAM 0 off, 1 on, 2 toggle

// Posted to the input thread's window.
inline constexpr UINT WM_TOUCHI_SETTINGS = WM_APP + 20;  // Settings*

struct PadInfo {
  bool present = false;
  std::wstring name;
  PadSize size{105, 70};
  bool sizeMeasured = false;  // reported by the device rather than estimated
  bool reportsSize = false;   // says how big each contact is, which helps spot palms
};

// What the touchpad is doing right now, for the settings window's live view.
struct LiveFrame {
  PadSize size;
  std::vector<Contact> contacts;
  std::vector<bool> resting;  // per contact: parked on the pad, not counted as a finger
  bool candidate = false;  // a finger is on an edge, not yet decided
  bool active = false;     // an edge gesture is running
  Edge edge = Edge::Left;
};

// For the on-screen indicator.
struct OsdInfo {
  Action action = Action::None;
  Edge edge = Edge::Bottom;  // the touchpad edge being swiped
  bool available = true;  // false: this display or device can't do it
  double level = 0;       // continuous actions, 0..1
  bool muted = false;
  int steps = 0;          // stepped actions: net steps in this gesture
  bool cancelled = false; // the gesture was a palm and has been undone: hide the popup
};

}  // namespace touchi
