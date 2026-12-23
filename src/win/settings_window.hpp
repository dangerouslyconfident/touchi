#pragma once

#include <windows.h>
#include <d2d1.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

#include "core/settings.hpp"
#include "win/app_messages.hpp"
#include "win/ui/widgets.hpp"

namespace touchi {

// What the settings window needs from the rest of the app.
struct SettingsHooks {
  std::function<void(const Settings&)> changed;  // applies at once; the app saves it
  std::function<void(bool open)> openChanged;
  std::function<void(const OsdInfo&)> previewPopup;
  std::function<bool()> autostartEnabled;
  std::function<bool(bool on)> setAutostart;   // false if Windows refused
  std::function<bool(bool on)> setRunAsAdmin;  // false if it didn't happen
  std::function<void()> openSettingsFolder;
};

// The app's mark: a touchpad with its right edge lit, on a rounded brand-coloured
// tile filling `r`. Shared by the settings window and the installer's artwork.
void drawAppBadge(ui::Canvas& c, const ui::Rect& r);

enum class SettingsPage : int { Edges, Popup, General, About };
inline constexpr int kSettingsPageCount = 4;

// Shared with the custom widgets drawn by the settings window.
struct SettingsState {
  Settings settings;
  PadInfo pad;
  LiveFrame live;
  bool hasLive = false;
  Edge selected = Edge::Left;
  bool appDark = false;
  RECT screen{0, 0, 1920, 1080};  // the window's monitor in DIPs, for the popup preview
  int profile = -1;  // the app profile being edited on the Edges page; -1 = the main edges

  EdgeSet& editEdges() {
    return profile >= 0 && profile < static_cast<int>(settings.apps.size())
               ? settings.apps[profile].edges
               : settings.edges;
  }
  const EdgeSet& editEdges() const { return const_cast<SettingsState*>(this)->editEdges(); }
  EdgeSettings& editEdge(Edge e) { return editEdges()[static_cast<int>(e)]; }
  const EdgeSettings& editEdge(Edge e) const { return editEdges()[static_cast<int>(e)]; }
};

// The settings window: a sidebar of pages, drawn with Direct2D in the app's
// light or dark theme. Changes apply immediately through hooks.changed.
class SettingsWindow : private ui::Host {
 public:
  SettingsWindow(HINSTANCE instance, std::filesystem::path settingsFile, SettingsHooks hooks);
  ~SettingsWindow() override;

  // `visible` = false builds the window without showing it (for offscreen snapshots).
  void show(const Settings& settings, const PadInfo& pad, bool visible = true);
  void showPage(SettingsPage page);
  // Shows an app profile's edges on the Edges page; -1 for the main ones.
  void showProfile(int index) { setProfile(index); }
  void close();
  bool isOpen() const { return hwnd_ != nullptr; }
  HWND hwnd() const { return hwnd_; }

  // Renders the open window, as it is now, into a PNG (no Mica): for screenshots and tests.
  bool snapshot(const std::wstring& pngPath);
  // Sends a click at a point given in DIPs, as if the mouse did it: for tests.
  void click(float x, float y);

  void setSettings(const Settings& settings);  // changed elsewhere, e.g. from the tray menu
  void setPadInfo(const PadInfo& pad);
  void setLiveFrame(const LiveFrame& frame);

 private:
  // ui::Host
  void invalidate() override;
  void animate() override;
  bool hasFocus(const ui::Widget* w) const override;
  void scrollIntoView(const ui::Widget* w) override;

  static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
  LRESULT handle(UINT msg, WPARAM wParam, LPARAM lParam);

  template <typename T, typename... Args>
  T* add(int page, Args&&... args) {
    auto w = std::make_unique<T>(std::forward<Args>(args)...);
    T* raw = w.get();
    raw->page = page;
    raw->host = this;
    widgets_.push_back(std::move(w));
    return raw;
  }

  void build();
  void layout();
  void layoutEdges(float x0, float cw);
  void layoutPopup(float x0, float cw);
  void layoutGeneral(float x0, float cw);
  void layoutAbout(float x0, float cw);
  void refresh();
  void applyTheme();
  void commit();
  void select(Edge edge);
  void setAction(Action action);
  void startTry();
  void showProfileMenu();
  void addProfile(const std::wstring& exePath);
  void setProfile(int index);
  void tryTick();
  bool pickColor(uint32_t& rgb);

  void paint();
  HRESULT render(ID2D1RenderTarget* target, bool transparent);
  bool ensureTarget();
  void resizeTarget();
  bool onPage(const ui::Widget* w) const;
  ui::Widget* hitTest(float x, float y) const;
  void toLocal(const ui::Widget* w, float& x, float& y) const;
  void updateHover(float x, float y);
  void setFocus(ui::Widget* w);
  void moveFocus(bool forward);
  void scrollBy(float dy);
  float dip(int px) const { return px * 96.0f / dpi_; }
  EdgeSettings& edge() { return state_.editEdge(state_.selected); }
  PopupSettings& popup() { return state_.settings.popup; }

  HINSTANCE instance_;
  std::filesystem::path settingsFile_;
  SettingsHooks hooks_;
  HWND hwnd_ = nullptr;
  UINT dpi_ = 96;
  HICON bigIcon_ = nullptr, smallIcon_ = nullptr;
  ui::Com<ID2D1HwndRenderTarget> target_;
  ui::Palette palette_;
  bool mica_ = false;

  SettingsState state_;
  SettingsPage page_ = SettingsPage::Edges;
  float clientW_ = 0, clientH_ = 0;  // DIPs
  float scrollY_ = 0, contentH_ = 0;

  std::vector<std::unique_ptr<ui::Widget>> widgets_;
  ui::Widget* hover_ = nullptr;
  ui::Widget* pressed_ = nullptr;
  ui::Widget* focus_ = nullptr;
  bool focusVisible_ = false;
  bool trackingMouse_ = false;
  bool confirmingReset_ = false;
  int tryStep_ = -1;
  ULONGLONG pageShownAt_ = 0;  // when the current page was switched to, for its fade-in

  // Sidebar
  ui::Widget* badge_ = nullptr;
  ui::Label* tagline_ = nullptr;
  ui::NavItem* nav_[kSettingsPageCount] = {};
  ui::Widget* navIndicator_ = nullptr;
  ui::Card* masterCard_ = nullptr;
  ui::Toggle* master_ = nullptr;
  // Headers, one per page
  ui::Label* titles_[kSettingsPageCount] = {};
  ui::Label* subtitles_[kSettingsPageCount] = {};
  // Edges
  ui::Widget* padView_ = nullptr;
  ui::Card* tipsCard_ = nullptr;
  ui::Label* tips_ = nullptr;
  ui::Card* typingCard_ = nullptr;
  ui::Segmented* typingGuard_ = nullptr;
  ui::Segmented* edgeTabs_ = nullptr;
  ui::Label* actionCaption_ = nullptr;
  ui::TileGrid* actions_ = nullptr;
  ui::Label* hint_ = nullptr;
  ui::Card* edgeCard_ = nullptr;
  ui::Slider* zone_ = nullptr;
  ui::Slider* sensitivity_ = nullptr;
  ui::Label* invertLabel_ = nullptr;
  ui::Toggle* invert_ = nullptr;
  ui::Label* speedLabel_ = nullptr;
  ui::Label* speedDescription_ = nullptr;
  ui::Toggle* speed_ = nullptr;
  ui::Button* profileButton_ = nullptr;
  ui::Label* keyForwardLabel_ = nullptr;
  ui::KeyField* keyForward_ = nullptr;
  ui::Label* keyBackwardLabel_ = nullptr;
  ui::KeyField* keyBackward_ = nullptr;
  // Popup
  ui::Toggle* showPopup_ = nullptr;
  ui::Widget* preview_ = nullptr;
  ui::Button* try_ = nullptr;
  ui::Widget* gallery_ = nullptr;
  ui::Card* placeCard_ = nullptr;
  ui::Label* positionLabel_ = nullptr;
  ui::Widget* picker_ = nullptr;
  ui::Label* followLabel_ = nullptr;
  ui::Label* followDescription_ = nullptr;
  ui::Toggle* follow_ = nullptr;
  ui::Label* popupThemeLabel_ = nullptr;
  ui::Segmented* popupTheme_ = nullptr;
  ui::Label* showNumberLabel_ = nullptr;
  ui::Toggle* showNumber_ = nullptr;
  ui::Card* lookCard_ = nullptr;
  ui::Slider* size_ = nullptr;
  ui::Slider* opacity_ = nullptr;
  ui::Slider* duration_ = nullptr;
  ui::Label* colorLabel_ = nullptr;
  ui::Swatches* swatches_ = nullptr;
  // General
  ui::Label* sections_[3] = {};
  ui::Card* themeCard_ = nullptr;
  ui::Segmented* appTheme_ = nullptr;
  ui::Card* autostartCard_ = nullptr;
  ui::Toggle* autostart_ = nullptr;
  ui::Card* adminCard_ = nullptr;
  ui::Toggle* admin_ = nullptr;
  ui::Card* fileCard_ = nullptr;
  ui::Button* openFolder_ = nullptr;
  ui::Card* resetCard_ = nullptr;
  ui::Button* reset_ = nullptr;
  ui::Button* resetCancel_ = nullptr;
  ui::Button* resetConfirm_ = nullptr;
  // About
  ui::Card* aboutCard_ = nullptr;
  ui::Widget* aboutBadge_ = nullptr;
  ui::Label* aboutName_ = nullptr;
  ui::Label* aboutVersion_ = nullptr;
  ui::Label* aboutTagline_ = nullptr;
  ui::Card* padCard_ = nullptr;
  ui::Card* elevationCard_ = nullptr;
  ui::Card* howCard_ = nullptr;
  ui::Label* howText_ = nullptr;
};

}  // namespace touchi
