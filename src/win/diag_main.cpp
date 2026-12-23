// touchi-diag: a console companion for touchi.
//
//   touchi-diag              what touchpads, displays and audio this machine has
//   touchi-diag live [secs]  print touchpad contacts and the gestures they make
//   touchi-diag bench        time report reading, the engine, app lookup, volume, brightness
//   touchi-diag osd <kind> [value] [style] [position] [theme] [size%]
//                       show the popup for a few seconds
//                       kind: brightness, volume, mute, seek, zoom, none
//                       style: bar, vertical, tile, minimal; theme: light, dark
//   touchi-diag icon <file>  write the app icon as a .ico file
//   touchi-diag popups <file.png>    draw every popup style, light and dark, into one image
//   touchi-diag installer-art <dir>  draw the installer's images (see installerArt)
//   touchi-diag ui <prefix> [steps]  build the settings window offscreen with test hooks (nothing
//                       is shown, saved or changed), run the steps and save snapshots:
//                       theme:<auto|light|dark>  page:<edges|popup|general|about>
//                       click:<x>,<y> (DIPs)  key:<vk>  wait:<ms>
//                       finger:<x>,<y>[,candidate|active|palm|resting[,<edge>]] (mm)  shot:<name>
//                       app:<exe>[,<top edge action>] (adds an app profile and shows it)
//                       wheel:<notches> (scrolls the page; negative is down)|active|palm[,<edge>]] (mm)  shot:<name>
//                       frame:<name> (a snapshot without waiting for animations)
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/gesture.hpp"
#include "win/autostart.hpp"
#include "win/brightness.hpp"
#include "win/folder_watcher.hpp"
#include "win/foreground.hpp"
#include "win/gdiplus_inc.hpp"
#include "win/osd.hpp"
#include "win/popup_render.hpp"
#include "win/settings_window.hpp"
#include "win/theme.hpp"
#include "win/touchpad.hpp"
#include "win/tray.hpp"
#include "win/volume.hpp"

using namespace touchi;

namespace {

class GdiplusSession {
 public:
  GdiplusSession() {
    Gdiplus::GdiplusStartupInput input;
    Gdiplus::GdiplusStartup(&token_, &input, nullptr);
  }
  ~GdiplusSession() { Gdiplus::GdiplusShutdown(token_); }

 private:
  ULONG_PTR token_ = 0;
};

int info() {
  std::printf("Touchpads\n");
  TouchpadReader reader;
  int found = 0;
  for (HANDLE device : TouchpadReader::findTouchpads()) {
    const TouchpadInfo* pad = reader.info(device);
    if (!pad) {
      std::printf("  (a touchpad collection that couldn't be parsed)\n");
      continue;
    }
    ++found;
    std::printf("  %s\n", narrow(pad->name).c_str());
    std::printf("    size        %.1f x %.1f mm (%s)\n", pad->size.width, pad->size.height,
                pad->sizeMeasured ? "reported by the device" : "estimated");
    std::printf("    resolution  %ld x %ld units\n", pad->logicalWidth, pad->logicalHeight);
    std::printf("    fingers     %d per report, palm flag %s, contact count %s, contact size %s\n",
                pad->fingerSlots, pad->hasConfidence ? "yes" : "no",
                pad->hasContactCount ? "yes" : "no", pad->hasContactSize ? "yes" : "no");
    std::printf("    reading     %s\n", pad->fastPath ? "direct (checked against HidP)" : "through HidP");
    std::printf("    path        %s\n", narrow(pad->path).c_str());
  }
  if (found == 0) std::printf("  No precision touchpad found.\n");

  std::printf("\nDisplays\n");
  EnumDisplayMonitors(
      nullptr, nullptr,
      [](HMONITOR monitor, HDC, LPRECT rect, LPARAM) -> BOOL {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof mi;
        GetMonitorInfoW(monitor, &mi);
        std::printf("  %s  %ldx%ld at %ld,%ld  %s, %u dpi\n", narrow(mi.szDevice).c_str(),
                    rect->right - rect->left, rect->bottom - rect->top, rect->left, rect->top,
                    isInternalDisplay(monitor) ? "built-in" : "external",
                    dpiForMonitor(monitor));
        return TRUE;
      },
      0);

  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT,
                       RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr);
  {
    std::printf("\nAudio\n");
    VolumeControl volume;
    double level = 0;
    bool muted = false;
    if (volume.open(level, muted))
      std::printf("  default output at %.0f%%%s\n", level * 100, muted ? ", muted" : "");
    else
      std::printf("  no default output device\n");
    // What "App volume" would find for each open app (read only).
    for (const RunningApp& app : runningApps()) {
      AppVolume appVolume;
      if (appVolume.open(exeKey(narrow(app.path)), level, muted))
        std::printf("  %s: its own volume %.0f%%%s\n", narrow(app.name).c_str(), level * 100,
                    muted ? ", muted" : "");
    }

    std::printf("\nBrightness (display under the pointer)\n");
    BrightnessControl brightness;
    POINT cursor{};
    GetCursorPos(&cursor);
    if (brightness.open(cursor, level)) {
      const char* method = brightness.method() == BrightnessControl::Method::Wmi ? "WMI" : "DDC/CI";
      std::printf("  %.0f%% through %s\n", level * 100, method);
    } else {
      std::printf("  can't be read on this display\n");
    }
  }
  CoUninitialize();
  return 0;
}

double steadyMs() {
  LARGE_INTEGER f, t;
  QueryPerformanceFrequency(&f);
  QueryPerformanceCounter(&t);
  return static_cast<double>(t.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
}

struct LiveState {
  TouchpadReader reader;
  GestureEngine engine;
  size_t lastCount = 0;
  int frames = 0;
};

LRESULT CALLBACK liveProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  auto* state = reinterpret_cast<LiveState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (msg == WM_INPUT && state) {
    const auto input = state->reader.onRawInput(
        reinterpret_cast<HRAWINPUT>(lParam), [state](const TouchpadInfo& pad, const TouchFrame& f) {
          EngineResult r = state->engine.update(f.contacts, f.button, pad.size, steadyMs());
          ++state->frames;
          // Print when the contact count changes, then every 10th frame.
          if (f.contacts.size() != state->lastCount || state->frames % 10 == 0) {
            std::printf("%2zu contact(s)%s", f.contacts.size(), f.button ? " [click]" : "");
            for (const Contact& c : f.contacts) {
              std::printf("  #%u (%.1f, %.1f)", c.id, c.x, c.y);
              if (c.sizeMm > 0) std::printf(" %.0fmm", c.sizeMm);
              if (state->engine.isPalm(c)) std::printf(" palm");
              if (state->engine.isResting(c)) std::printf(" resting");
            }
            std::printf("\n");
            state->lastCount = f.contacts.size();
          }
          static const char* kTypes[] = {"BEGIN", "move", "END", "CANCEL"};
          for (const GestureEvent& e : r.events)
            std::printf("    %-6s %-11s %+.2f mm  %.0f mm/s\n", kTypes[static_cast<int>(e.type)],
                        edgeName(e.edge), e.travelMm, e.speedMmS);
          if (r.releasePointer) std::printf("    (not an edge gesture: cursor released)\n");
          std::fflush(stdout);
        });
    if (input == TouchpadReader::Input::KeyPress) {
      state->engine.noteTyping(steadyMs());
      std::printf("    (typing: swipes ignored for a moment)\n");
      std::fflush(stdout);
    }
  }
  if (msg == WM_TIMER) PostQuitMessage(0);
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int live(int seconds) {
  LiveState state;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = liveProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"TouchiDiagLive";
  RegisterClassExW(&wc);
  HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                              wc.hInstance, nullptr);
  SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));
  if (!TouchpadReader::registerWindow(hwnd)) {
    std::printf("Couldn't register for touchpad input.\n");
    return 1;
  }
  TouchpadReader::watchKeyboard(hwnd, true);  // for the typing guard
  std::printf("Listening for %d seconds with the default edge settings. Touch the pad.\n", seconds);
  std::fflush(stdout);
  SetTimer(hwnd, 1, seconds * 1000, nullptr);
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
  return 0;
}

int osdDemo(const std::wstring& kind, double value, int argc, wchar_t** argv) {
  GdiplusSession gdiplus;
  Osd osd;
  if (!osd.create(GetModuleHandleW(nullptr))) return 1;
  // The optional style, position, theme and size go through the settings parser.
  std::string ini = "[popup]\n";
  const char* keys[] = {"style", "position", "theme", "size_percent"};
  for (int i = 0; i < 4 && 4 + i < argc; ++i) ini += std::string(keys[i]) + "=" + narrow(argv[4 + i]) + "\n";
  const Settings settings = parseSettings(ini);
  osd.configure(settings.popup, !appsUseLightTheme());
  OsdInfo info;
  info.edge = Edge::Right;
  if (kind == L"brightness") info.action = Action::Brightness, info.level = value / 100;
  else if (kind == L"volume") info.action = Action::Volume, info.level = value / 100;
  else if (kind == L"mute") info.action = Action::Volume, info.muted = true;
  else if (kind == L"seek") info.action = Action::Seek, info.steps = static_cast<int>(value);
  else if (kind == L"zoom") info.action = Action::Zoom, info.steps = static_cast<int>(value);
  else if (kind == L"none") info.action = Action::Brightness, info.available = false;
  else return std::printf("Unknown kind.\n"), 1;

  // Like a real swipe: an update every 8 ms for two seconds (levels glide up
  // and back to `value`), then nothing while the popup waits and fades out.
  MSG msg;
  const ULONGLONG start = GetTickCount64();
  const double target = info.level;
  while (GetTickCount64() - start < 2000) {
    if (isContinuous(info.action) && info.available && !info.muted) {
      const double t = static_cast<double>(GetTickCount64() - start) / 2000;
      info.level = std::clamp(target + 0.2 * std::sin(t * 6.2831853), 0.0, 1.0);
    }
    osd.show(info);
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    Sleep(8);
  }
  const ULONGLONG released = GetTickCount64();
  while (osd.visible() && GetTickCount64() - released < 6000) {
    if (MsgWaitForMultipleObjects(0, nullptr, FALSE, 100, QS_ALLINPUT) == WAIT_OBJECT_0)
      while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
  }
  std::printf("%s %llu ms after the last update\n", osd.visible() ? "still showing" : "faded out",
              GetTickCount64() - released);
  return osd.visible() ? 1 : 0;
}

// Small sizes are stored as plain 32-bit bitmaps, which everything reads; the
// 256 px one as PNG, as Windows itself does.
std::vector<BYTE> iconBitmapEntry(Gdiplus::Bitmap& argb, int size) {
  Gdiplus::BitmapData data{};
  Gdiplus::Rect all(0, 0, size, size);
  argb.LockBits(&all, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &data);
  const int maskStride = ((size + 31) / 32) * 4;
  BITMAPINFOHEADER header{};
  header.biSize = sizeof header;
  header.biWidth = size;
  header.biHeight = size * 2;  // colour plus mask
  header.biPlanes = 1;
  header.biBitCount = 32;
  header.biSizeImage = static_cast<DWORD>(size * size * 4 + maskStride * size);
  std::vector<BYTE> out(sizeof header);
  std::memcpy(out.data(), &header, sizeof header);
  std::vector<BYTE> mask(static_cast<size_t>(maskStride) * size, 0);
  for (int y = size - 1; y >= 0; --y) {  // bottom-up
    const BYTE* row = static_cast<const BYTE*>(data.Scan0) + y * data.Stride;
    out.insert(out.end(), row, row + size * 4);
    for (int x = 0; x < size; ++x)
      if (row[x * 4 + 3] == 0) mask[(size - 1 - y) * maskStride + x / 8] |= 0x80 >> (x % 8);
  }
  argb.UnlockBits(&data);
  out.insert(out.end(), mask.begin(), mask.end());
  return out;
}

int writeIcon(const wchar_t* path) {
  GdiplusSession gdiplus;
  CLSID pngEncoder{};
  UINT count = 0, bytes = 0;
  Gdiplus::GetImageEncodersSize(&count, &bytes);
  std::vector<BYTE> buffer(bytes);
  auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buffer.data());
  Gdiplus::GetImageEncoders(count, bytes, encoders);
  for (UINT i = 0; i < count; ++i)
    if (wcscmp(encoders[i].MimeType, L"image/png") == 0) pngEncoder = encoders[i].Clsid;

  const int sizes[] = {16, 20, 24, 32, 40, 48, 64, 256};
  std::vector<std::vector<BYTE>> images;
  for (int size : sizes) {
    Gdiplus::Bitmap argb(size, size, PixelFormat32bppARGB);
    {
      Gdiplus::Graphics g(&argb);
      g.Clear(Gdiplus::Color(0, 0, 0, 0));
      drawAppIcon(g, static_cast<float>(size), IconStyle::Colour);
    }
    if (size < 256) {
      images.push_back(iconBitmapEntry(argb, size));
      continue;
    }
    IStream* stream = nullptr;
    CreateStreamOnHGlobal(nullptr, TRUE, &stream);
    argb.Save(stream, &pngEncoder, nullptr);
    STATSTG stat{};
    stream->Stat(&stat, STATFLAG_NONAME);
    std::vector<BYTE> png(static_cast<size_t>(stat.cbSize.QuadPart));
    LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    ULONG read = 0;
    stream->Read(png.data(), static_cast<ULONG>(png.size()), &read);
    stream->Release();
    images.push_back(std::move(png));
  }

  FILE* f = _wfopen(path, L"wb");
  if (!f) return std::printf("Couldn't write the file.\n"), 1;
  const WORD header[3] = {0, 1, static_cast<WORD>(images.size())};
  std::fwrite(header, sizeof header, 1, f);
  DWORD offset = 6 + 16 * static_cast<DWORD>(images.size());
  for (size_t i = 0; i < images.size(); ++i) {
    const BYTE dim = sizes[i] >= 256 ? 0 : static_cast<BYTE>(sizes[i]);
    const BYTE entry[8] = {dim, dim, 0, 0, 1, 0, 32, 0};
    const DWORD size = static_cast<DWORD>(images[i].size());
    std::fwrite(entry, sizeof entry, 1, f);
    std::fwrite(&size, 4, 1, f);
    std::fwrite(&offset, 4, 1, f);
    offset += size;
  }
  for (const auto& image : images) std::fwrite(image.data(), image.size(), 1, f);
  std::fclose(f);
  std::printf("Wrote %zu sizes.\n", images.size());
  return 0;
}

void pump(int ms) {
  const ULONGLONG until = GetTickCount64() + ms;
  MSG msg;
  while (GetTickCount64() < until) {
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    Sleep(10);
  }
}

PadInfo currentPad() {
  PadInfo info;
  TouchpadReader reader;
  for (HANDLE device : TouchpadReader::findTouchpads()) {
    if (const TouchpadInfo* pad = reader.info(device)) {
      info.present = true;
      info.name = pad->name;
      info.size = pad->size;
      info.sizeMeasured = pad->sizeMeasured;
      break;
    }
  }
  return info;
}

int uiTest(const std::wstring& prefix, int argc, wchar_t** argv) {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  GdiplusSession gdiplus;
  Settings settings = Settings::defaults();
  SettingsHooks hooks;
  hooks.changed = [&](const Settings& s) { settings = s; };
  hooks.autostartEnabled = [] { return false; };
  hooks.setAutostart = [](bool) { return true; };
  hooks.setRunAsAdmin = [](bool) { return false; };
  SettingsWindow window(GetModuleHandleW(nullptr), L"C:\\Users\\you\\AppData\\Roaming\\touchi\\settings.ini",
                        std::move(hooks));
  const PadInfo pad = currentPad();
  window.show(settings, pad, false);  // offscreen: nothing appears on the screen
  pump(300);

  for (int i = 3; i < argc; ++i) {
    const std::wstring step = argv[i];
    const size_t colon = step.find(L':');
    const std::wstring verb = step.substr(0, colon);
    const std::wstring arg = colon == std::wstring::npos ? L"" : step.substr(colon + 1);
    if (verb == L"theme") {
      Settings s = settings;
      s.theme = arg == L"dark" ? Appearance::Dark : arg == L"light" ? Appearance::Light : Appearance::Auto;
      settings = s;
      window.setSettings(settings);
    } else if (verb == L"page") {
      window.showPage(arg == L"popup"     ? SettingsPage::Popup
                      : arg == L"general" ? SettingsPage::General
                      : arg == L"about"   ? SettingsPage::About
                                          : SettingsPage::Edges);
    } else if (verb == L"click") {
      float x = 0, y = 0;
      swscanf(arg.c_str(), L"%f,%f", &x, &y);
      window.click(x, y);
    } else if (verb == L"key") {
      const UINT vk = static_cast<UINT>(std::wcstoul(arg.c_str(), nullptr, 0));
      SendMessageW(window.hwnd(), WM_KEYDOWN, vk, 0);
      SendMessageW(window.hwnd(), WM_KEYUP, vk, 0);
    } else if (verb == L"wait") {
      pump(_wtoi(arg.c_str()));
    } else if (verb == L"finger") {
      LiveFrame frame;
      frame.size = pad.present ? pad.size : PadSize{105, 70};
      double x = 0, y = 0;
      wchar_t state[32] = L"", edge[32] = L"";
      swscanf(arg.c_str(), L"%lf,%lf,%31l[a-z],%31l[a-z]", &x, &y, state, edge);
      frame.contacts.push_back({1, x, y, wcscmp(state, L"palm") == 0});
      frame.resting.push_back(wcscmp(state, L"resting") == 0);
      frame.candidate = wcscmp(state, L"candidate") == 0;
      frame.active = wcscmp(state, L"active") == 0;
      for (Edge e : kAllEdges)
        if (widen(edgeId(e)) == edge) frame.edge = e;
      window.setLiveFrame(frame);
    } else if (verb == L"app") {  // app:<exe>[,<action on the top edge>]: adds a profile and shows it
      const size_t comma = arg.find(L',');
      AppProfile app;
      app.exe = exeKey(narrow(arg.substr(0, comma)));
      app.name = app.exe == "vlc.exe" ? "VLC media player" : app.exe;
      app.edges = settings.edges;
      if (comma != std::wstring::npos) parseAction(narrow(arg.substr(comma + 1)), app.edge(Edge::Top).action);
      settings.apps.push_back(app);
      window.setSettings(settings);
      window.showProfile(static_cast<int>(settings.apps.size()) - 1);
    } else if (verb == L"wheel") {  // wheel:<notches>, negative scrolls down
      const POINT inside = {400, 400};
      SendMessageW(window.hwnd(), WM_MOUSEWHEEL, MAKEWPARAM(0, _wtoi(arg.c_str()) * WHEEL_DELTA),
                   MAKELPARAM(inside.x, inside.y));
    } else if (verb == L"shot" || verb == L"frame") {
      if (verb == L"shot") pump(250);  // let animations finish; a frame catches them midway
      const std::wstring path = prefix + L"-" + arg + L".png";
      std::printf("%s %s\n", window.snapshot(path) ? "saved" : "FAILED", narrow(path).c_str());
    } else {
      std::printf("unknown step: %s\n", narrow(step).c_str());
    }
    pump(60);
  }
  window.close();
  CoUninitialize();
  return 0;
}

// Registers the sign-in task under a test name without admin rights, checks
// Windows accepted it, and deletes it again.
int taskTest() {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const std::wstring name = L"touchi self-test (safe to delete)";
  const bool registered = autostart_test::registerTask(name, false);
  const bool exists = autostart_test::taskExists(name);
  const bool deleted = autostart_test::deleteTask(name);
  const bool gone = !autostart_test::taskExists(name);
  std::printf("register %s, found %s, delete %s, gone %s\n", registered ? "ok" : "FAILED",
              exists ? "yes" : "no", deleted ? "ok" : "FAILED", gone ? "yes" : "NO");
  std::printf("elevated now: %s\n", isElevated() ? "yes" : "no");
  CoUninitialize();
  return registered && exists && deleted && gone ? 0 : 1;
}

int popupSheet(const std::wstring& path) {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  struct Sample {
    OsdInfo info;
  };
  OsdInfo level;
  level.action = Action::Volume;
  level.level = 0.62;
  OsdInfo steps;
  steps.action = Action::Seek;
  steps.steps = 3;
  OsdInfo none;
  none.action = Action::Brightness;
  none.available = false;
  const OsdInfo samples[] = {level, steps, none};

  const float cellW = 320, cellH = 250, dpi = 144;
  const float sheetW = cellW * 3, sheetH = cellH * kPopupStyleCount * 2;
  const bool ok = ui::renderToPng(
      path, static_cast<UINT>(sheetW * dpi / 96), static_cast<UINT>(sheetH * dpi / 96), dpi,
      [&](ID2D1RenderTarget* t) {
        t->BeginDraw();
        ui::Canvas c(t);
        c.clear(ui::Color::rgb(0x808080));
        for (int dark = 0; dark < 2; ++dark) {
          for (int st = 0; st < kPopupStyleCount; ++st) {
            const float y = (dark * kPopupStyleCount + st) * cellH;
            c.fillGradient({0, y, sheetW, cellH}, 0,
                           dark ? ui::Color::rgb(0x1D3B6E) : ui::Color::rgb(0x8EC5FC),
                           dark ? ui::Color::rgb(0x5A2D6E) : ui::Color::rgb(0xE0C3FC), false);
            PopupSettings ps;
            ps.style = static_cast<PopupStyle>(st);
            ps.theme = dark ? Appearance::Dark : Appearance::Light;
            const PopupLook look = popupLook(ps, dark);
            for (int k = 0; k < 3; ++k) {
              const D2D1_SIZE_F size = popupSize(look, samples[k]);
              const float x = k * cellW + (cellW - size.width) / 2;
              drawPopup(c, {x, y + (cellH - size.height) / 2, size.width, size.height}, look,
                        samples[k], true);
            }
          }
        }
        t->EndDraw();
      });
  std::printf("%s %s\n", ok ? "saved" : "FAILED", narrow(path).c_str());
  CoUninitialize();
  return ok ? 0 : 1;
}

// The installer's two images, as PNGs in `dir`, each at a few sizes so Setup
// can pick a sharp one for the screen's DPI:
//   wizard-<w>.png  the tall banner on the last page (164:314, drawn at 202 x 386)
//   small-<n>.png   the square mark at the top right of the other pages
int installerArt(const std::wstring& dir) {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  CreateDirectoryW(dir.c_str(), nullptr);
  using ui::Color;
  using ui::Rect;
  const auto white = [](float a) { return Color{1, 1, 1, a}; };
  bool ok = true;

  for (const UINT widthPx : {202u, 336u, 534u}) {
    const UINT heightPx = static_cast<UINT>(std::lround(widthPx * 386.0 / 202.0));
    const float dpi = 96.0f * widthPx / 202.0f;  // draw in 202-wide units at any size
    const float W = 202, H = heightPx * 96.0f / dpi;
    const std::wstring path = dir + L"\\wizard-" + std::to_wstring(widthPx) + L".png";
    ok = ui::renderToPng(path, widthPx, heightPx, dpi, [&](ID2D1RenderTarget* t) {
      t->BeginDraw();
      ui::Canvas c(t);
      c.clear({0, 0, 0, 0});
      c.fillGradient({0, 0, W, H}, 0, Color::rgb(kBrandTop), Color::rgb(kBrandBottom), false);
      for (int i = 0; i < 24; ++i) {  // soft light from the top right
        const float f = 1 - i / 24.0f;
        c.fillCircle(W * 0.85f, H * 0.12f, 170 * f, white(0.007f));
      }

      ui::TextStyle mark = ui::textStyle(40, DWRITE_FONT_WEIGHT_SEMI_BOLD, ui::Align::Center);
      mark.font = ui::Font::Display;
      c.text(L"touchi", {0, 50, W, 52}, mark, white(1));
      ui::TextStyle tag = ui::textStyle(13, DWRITE_FONT_WEIGHT_REGULAR, ui::Align::Center);
      tag.wrap = true;
      c.text(L"Edge gestures for\nyour touchpad", {0, 104, W, 40}, tag, white(0.82f));

      // A touchpad with its right edge in use: a finger sliding up the lit strip.
      const Rect pad{31, 186, 140, 92};
      c.fillRound(pad, 12, white(0.1f));
      c.pushRoundClip(pad, 12);
      c.fillRect({pad.x, pad.y, 12, pad.h}, white(0.08f));
      c.fillRect({pad.x, pad.y, pad.w, 10}, white(0.08f));
      c.fillRect({pad.x, pad.bottom() - 10, pad.w, 10}, white(0.08f));
      c.fillRect({pad.right() - 16, pad.y, 16, pad.h}, white(0.32f));
      c.popLayer();
      c.strokeRound(pad, 12, white(0.9f), 2.5f);
      const float fx = pad.right() - 8, fy = pad.y + 32;
      for (int i = 1; i <= 3; ++i) c.fillCircle(fx, fy + 12 + i * 10, 2.6f, white(0.55f - i * 0.13f));
      c.fillCircle(fx, fy, 12, white(0.22f));
      c.fillCircle(fx, fy, 7.5f, white(1));

      // ...and what it does.
      PopupSettings ps;
      ps.style = PopupStyle::Bar;
      ps.theme = Appearance::Light;
      ps.systemAccent = false;
      ps.accent = kBrandBottom;
      const PopupLook look = popupLook(ps, false);
      OsdInfo info;
      info.action = Action::Volume;
      info.level = 0.7;
      const D2D1_SIZE_F size = popupSize(look, info);
      const float k = 150 / size.width;
      drawPopup(c, {(W - 150) / 2, 304, 150, size.height * k}, look, info, true);
      t->EndDraw();
    }) && ok;
    std::printf("%s %s\n", ok ? "saved" : "FAILED", narrow(path).c_str());
  }

  for (const UINT px : {58u, 97u, 159u}) {
    const std::wstring path = dir + L"\\small-" + std::to_wstring(px) + L".png";
    ok = ui::renderToPng(path, px, px, 96, [&](ID2D1RenderTarget* t) {
      t->BeginDraw();
      ui::Canvas c(t);
      c.clear({0, 0, 0, 0});
      const float inset = px * 0.08f;
      drawAppBadge(c, {inset, inset, px - 2 * inset, px - 2 * inset});
      t->EndDraw();
    }) && ok;
    std::printf("%s %s\n", ok ? "saved" : "FAILED", narrow(path).c_str());
  }
  CoUninitialize();
  return ok ? 0 : 1;
}

// Checks that a change to the settings file reaches the app: writes one in a
// scratch folder and waits for the folder watcher's message.
int watchTest() {
  wchar_t temp[MAX_PATH];
  GetTempPathW(MAX_PATH, temp);
  const std::filesystem::path folder =
      std::filesystem::path(temp) / (L"touchi-watch-test-" + std::to_wstring(GetCurrentProcessId()));
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  const std::filesystem::path file = folder / L"settings.ini";
  HWND window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
  constexpr UINT kChanged = WM_APP + 7;
  auto waitFor = [&](int ms) {
    const double until = steadyMs() + ms;
    MSG msg;
    while (steadyMs() < until) {
      while (PeekMessageW(&msg, window, kChanged, kChanged, PM_REMOVE))
        if (msg.message == kChanged) return true;
      Sleep(5);
    }
    return false;
  };
  FolderWatcher watcher;
  const bool started = watcher.start(folder, window, kChanged);
  Settings s = Settings::defaults();
  s.enabled = false;
  const double start = steadyMs();
  saveSettings(file, s);  // written beside, then renamed over: as the app does
  const bool sawSave = waitFor(2000);
  const double latency = steadyMs() - start;
  waitFor(100);  // the rest of that save's notifications
  {
    std::ofstream edit(file, std::ios::app);  // a hand edit
    edit << "\n# edited\n";
  }
  const bool sawEdit = waitFor(2000);
  Settings back = Settings::defaults();
  const bool readBack = loadSettings(file, back) && !back.enabled;
  watcher.stop();
  DestroyWindow(window);
  std::filesystem::remove_all(folder, ec);
  std::printf("watch %s, save noticed %s (%.0f ms), edit noticed %s, read back %s\n",
              started ? "ok" : "FAILED", sawSave ? "yes" : "NO", latency, sawEdit ? "yes" : "NO",
              readBack ? "ok" : "FAILED");
  return started && sawSave && sawEdit && readBack ? 0 : 1;
}

// Times the hot paths: reading touchpad reports, the gesture engine, finding
// the app in front, and opening the volume and brightness controls.
int bench() {
  auto msSince = [](double start) { return steadyMs() - start; };
  std::printf("Touchpad reports\n");
  TouchpadReader reader;
  bool anyPad = false;
  for (HANDLE device : TouchpadReader::findTouchpads()) {
    const TouchpadInfo* pad = reader.info(device);
    if (!pad) continue;
    anyPad = true;
    double hidp = 0, fast = 0;
    reader.benchmark(device, 2000, hidp, fast);  // warm up
    if (reader.benchmark(device, 200000, hidp, fast))
      std::printf("  %s: %.0f ns per report through HidP, %.0f ns direct (%.1fx faster)\n",
                  narrow(pad->name).c_str(), hidp, fast, hidp / fast);
    else
      std::printf("  %s: read through HidP only\n", narrow(pad->name).c_str());
  }
  if (!anyPad) std::printf("  no precision touchpad\n");

  std::printf("\nGesture engine\n");
  {
    GestureEngine engine;
    engine.setSettings(Settings::defaults());
    const PadSize size{110, 70};
    std::vector<Contact> contacts(1);
    const int frames = 1000000;
    double now = 0;
    const double start = steadyMs();
    for (int i = 0; i < frames; ++i) {
      const int t = i % 100;  // land on the right edge, swipe up, lift
      now += 8;
      if (t == 99) contacts.clear();
      else contacts.assign(1, {static_cast<uint32_t>(i / 100), 107, 65.0 - t * 0.6});
      engine.update(contacts, false, size, now);
    }
    std::printf("  %.0f ns per frame (a swipe a second at 125 Hz is %.4f%% of one core)\n",
                msSince(start) * 1e6 / frames, msSince(start) * 1e6 / frames * 125 / 1e7);
  }

  std::printf("\nApp in front\n");
  {
    ForegroundApp app;
    double start = steadyMs();
    const std::string exe = app.exe();
    const double first = msSince(start);
    start = steadyMs();
    for (int i = 0; i < 10000; ++i) app.exe();
    std::printf("  %s: %.0f us to look up, %.2f us when unchanged\n", exe.c_str(), first * 1000,
                msSince(start) * 1000 / 10000);
  }

  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT,
                       RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr);
  {
    std::printf("\nVolume\n");
    VolumeControl volume;
    double level = 0;
    bool muted = false;
    double start = steadyMs();
    const bool ok = volume.open(level, muted);
    std::printf("  open %.2f ms", msSince(start));
    if (ok) {
      start = steadyMs();
      for (int i = 0; i < 100; ++i) volume.read(level, muted);
      std::printf(", read again %.1f us", msSince(start) * 1000 / 100);
    }
    std::printf("\n");

    std::printf("\nBrightness\n");
    BrightnessControl brightness;
    POINT cursor{};
    GetCursorPos(&cursor);
    for (int round = 0; round < 2; ++round) {
      start = steadyMs();
      const bool opened = brightness.open(cursor, level);
      std::printf("  open (%s) %.1f ms", round == 0 ? "first" : "again", msSince(start));
      if (opened) {
        start = steadyMs();
        brightness.set(level + 0.011);  // a hair brighter, then back
        brightness.set(level);
        std::printf(", set %.1f ms", msSince(start) / 2);
      }
      std::printf("\n");
    }
  }
  CoUninitialize();
  return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  const std::wstring command = argc > 1 ? argv[1] : L"info";
  if (command == L"info") return info();
  if (command == L"live") return live(argc > 2 ? std::max(1, _wtoi(argv[2])) : 30);
  if (command == L"osd" && argc > 2)
    return osdDemo(argv[2], argc > 3 ? _wtof(argv[3]) : 60, argc, argv);
  if (command == L"icon" && argc > 2) return writeIcon(argv[2]);
  if (command == L"popups" && argc > 2) return popupSheet(argv[2]);
  if (command == L"installer-art" && argc > 2) return installerArt(argv[2]);
  if (command == L"task-test") return taskTest();
  if (command == L"bench") return bench();
  if (command == L"watch-test") return watchTest();
  if (command == L"ui" && argc > 2) return uiTest(argv[2], argc, argv);
  std::printf(
      "usage: touchi-diag [info | live [seconds] | icon <file.ico> |\n"
      "               osd <brightness|volume|mute|seek|zoom|none> [value] [style] [position]"
      " [theme] [size%%]]\n");
  return 2;
}
