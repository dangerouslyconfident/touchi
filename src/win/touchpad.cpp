#include "win/touchpad.hpp"

// clang-format off
#include <winternl.h>  // NTSTATUS, used by the HID headers
#include <hidsdi.h>
#include <hidpi.h>
// clang-format on

#include <algorithm>
#include <cmath>
#include <cwctype>

#include "win/keys.hpp"

namespace touchi {
namespace {

constexpr USAGE kPageGenericDesktop = 0x01;
constexpr USAGE kPageDigitizer = 0x0D;
constexpr USAGE kPageButton = 0x09;
constexpr USAGE kUsageTouchPad = 0x05;
constexpr USAGE kUsageX = 0x30;
constexpr USAGE kUsageY = 0x31;
constexpr USAGE kUsageTipSwitch = 0x42;
constexpr USAGE kUsageConfidence = 0x47;
constexpr USAGE kUsageContactId = 0x51;
constexpr USAGE kUsageContactCount = 0x54;

bool covers(const HIDP_VALUE_CAPS& c, USAGE page, USAGE usage) {
  if (c.UsagePage != page) return false;
  return c.IsRange ? usage >= c.Range.UsageMin && usage <= c.Range.UsageMax
                   : c.NotRange.Usage == usage;
}

bool covers(const HIDP_BUTTON_CAPS& c, USAGE page, USAGE usage) {
  if (c.UsagePage != page) return false;
  return c.IsRange ? usage >= c.Range.UsageMin && usage <= c.Range.UsageMax
                   : c.NotRange.Usage == usage;
}

// Some descriptors give an unsigned maximum that does not fit the signed field.
LONG logicalMax(const HIDP_VALUE_CAPS& c) {
  if (c.LogicalMax > c.LogicalMin || c.BitSize == 0 || c.BitSize >= 32) return c.LogicalMax;
  return static_cast<LONG>((1UL << c.BitSize) - 1);
}

// Physical extent of an axis in mm, or 0 if the descriptor doesn't say.
double physicalExtentMm(const HIDP_VALUE_CAPS& c) {
  const double range = double(c.PhysicalMax) - double(c.PhysicalMin);
  if (range <= 0) return 0;
  int exponent = static_cast<int>(c.UnitsExp & 0xF);
  if (exponent >= 8) exponent -= 16;  // 4-bit two's complement
  const double value = range * std::pow(10.0, exponent);
  double mm = 0;
  if (c.Units == 0x11) mm = value * 10.0;       // centimetres
  else if (c.Units == 0x13) mm = value * 25.4;  // inches
  return (mm >= 20 && mm <= 400) ? mm : 0;
}

std::wstring trimmed(std::wstring s) {
  while (!s.empty() && (std::iswspace(s.back()) || s.back() == L'\0')) s.pop_back();
  size_t start = 0;
  while (start < s.size() && std::iswspace(s[start])) ++start;
  return s.substr(start);
}

// The hardware ID in the device path, e.g. "ELAN0304" from \\?\HID#ELAN0304&Col03#...
std::wstring hardwareId(const std::wstring& path) {
  const size_t start = path.find(L"HID#");
  if (start == std::wstring::npos) return {};
  const size_t end = path.find_first_of(L"&#", start + 4);
  return path.substr(start + 4, end == std::wstring::npos ? std::wstring::npos : end - start - 4);
}

// Touchpads on I2C usually call themselves "HIDI2C Device", which says nothing,
// but the ACPI hardware ID starts with the vendor's code.
std::wstring vendorName(const std::wstring& id) {
  struct Vendor {
    const wchar_t* prefix;
    const wchar_t* name;
  };
  static constexpr Vendor kVendors[] = {
      {L"ELAN", L"ELAN"},   {L"SYNA", L"Synaptics"}, {L"ALPS", L"Alps"}, {L"ALP", L"Alps"},
      {L"FTCS", L"FocalTech"}, {L"FTE", L"FocalTech"}, {L"GXTP", L"Goodix"}, {L"PIXA", L"PixArt"},
      {L"ATML", L"Microchip"}, {L"CYAP", L"Cypress"}, {L"MSFT", L"Microsoft"},
      {L"APPL", L"Apple"}, {L"BLTP", L"Bltp"}, {L"SNSL", L"Sensel"}, {L"CUST", L"Custom"},
  };
  for (const Vendor& v : kVendors)
    if (_wcsnicmp(id.c_str(), v.prefix, wcslen(v.prefix)) == 0) return v.name;
  return {};
}

std::wstring productName(const std::wstring& path) {
  std::wstring m, p;
  HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    wchar_t manufacturer[128] = {}, product[128] = {};
    HidD_GetManufacturerString(h, manufacturer, sizeof manufacturer - sizeof(wchar_t));
    HidD_GetProductString(h, product, sizeof product - sizeof(wchar_t));
    CloseHandle(h);
    m = trimmed(manufacturer);
    p = trimmed(product);
  }
  const bool generic = p.empty() || p.find(L"HID") != std::wstring::npos;
  if (generic) {
    const std::wstring id = hardwareId(path);
    const std::wstring vendor = vendorName(id);
    if (!vendor.empty()) return vendor + L" touchpad (" + id + L")";
    if (!id.empty()) return L"Touchpad (" + id + L")";
  }
  if (!m.empty() && p.rfind(m, 0) != 0) return trimmed(m + L" " + p);
  return p.empty() ? m : p;
}

}  // namespace

struct TouchpadReader::Device {
  TouchpadInfo info;
  bool usable = false;
  std::vector<BYTE> preparsedBytes;
  PHIDP_PREPARSED_DATA preparsed() {
    return reinterpret_cast<PHIDP_PREPARSED_DATA>(preparsedBytes.data());
  }

  struct Slot {
    USHORT link = 0;
    LONG xMin = 0, xMax = 0, yMin = 0, yMax = 0;
    bool hasX = false, hasY = false;
  };
  std::vector<Slot> slots;  // one per finger collection, in report order
  USHORT contactCountLink = 0;
  bool hasButton = false;
  USHORT buttonLink = 0;
  std::vector<USAGE> usageBuffer;

  // Frame assembly: in hybrid mode one frame spans several reports, and only
  // the first carries the contact count.
  ULONG expected = 0;
  ULONG received = 0;
  TouchFrame pending;
};

TouchpadReader::TouchpadReader() = default;
TouchpadReader::~TouchpadReader() = default;

std::vector<HANDLE> TouchpadReader::findTouchpads() {
  std::vector<HANDLE> result;
  UINT count = 0;
  if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || count == 0)
    return result;
  std::vector<RAWINPUTDEVICELIST> list(count);
  count = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
  if (count == static_cast<UINT>(-1)) return result;
  for (UINT i = 0; i < count; ++i) {
    if (list[i].dwType != RIM_TYPEHID) continue;
    RID_DEVICE_INFO info{};
    info.cbSize = sizeof info;
    UINT size = sizeof info;
    if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &size) ==
        static_cast<UINT>(-1))
      continue;
    if (info.hid.usUsagePage == kPageDigitizer && info.hid.usUsage == kUsageTouchPad)
      result.push_back(list[i].hDevice);
  }
  return result;
}

bool TouchpadReader::registerWindow(HWND hwnd) {
  RAWINPUTDEVICE rid{};
  rid.usUsagePage = kPageDigitizer;
  rid.usUsage = kUsageTouchPad;
  rid.dwFlags = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
  rid.hwndTarget = hwnd;
  return RegisterRawInputDevices(&rid, 1, sizeof rid) != FALSE;
}

bool TouchpadReader::watchKeyboard(HWND hwnd, bool on) {
  RAWINPUTDEVICE rid{};
  rid.usUsagePage = kPageGenericDesktop;
  rid.usUsage = 0x06;  // keyboard
  rid.dwFlags = on ? RIDEV_INPUTSINK : RIDEV_REMOVE;
  rid.hwndTarget = on ? hwnd : nullptr;
  return RegisterRawInputDevices(&rid, 1, sizeof rid) != FALSE;
}

TouchpadReader::Device* TouchpadReader::device(HANDLE handle) {
  if (handle == nullptr) return nullptr;
  auto it = devices_.find(handle);
  if (it != devices_.end()) return it->second.get();

  auto d = std::make_unique<Device>();
  Device* raw = d.get();
  devices_.emplace(handle, std::move(d));  // cached even if unusable, so we look only once
  raw->info.handle = handle;

  RID_DEVICE_INFO rdi{};
  rdi.cbSize = sizeof rdi;
  UINT size = sizeof rdi;
  if (GetRawInputDeviceInfoW(handle, RIDI_DEVICEINFO, &rdi, &size) == static_cast<UINT>(-1) ||
      rdi.dwType != RIM_TYPEHID || rdi.hid.usUsagePage != kPageDigitizer ||
      rdi.hid.usUsage != kUsageTouchPad)
    return raw;

  UINT nameLen = 0;
  GetRawInputDeviceInfoW(handle, RIDI_DEVICENAME, nullptr, &nameLen);
  if (nameLen > 0) {
    std::wstring path(nameLen, L'\0');
    if (GetRawInputDeviceInfoW(handle, RIDI_DEVICENAME, path.data(), &nameLen) !=
        static_cast<UINT>(-1)) {
      path.resize(wcsnlen(path.c_str(), path.size()));
      raw->info.path = path;
      raw->info.name = productName(path);
    }
  }
  if (raw->info.name.empty()) raw->info.name = L"Precision touchpad";

  UINT ppSize = 0;
  GetRawInputDeviceInfoW(handle, RIDI_PREPARSEDDATA, nullptr, &ppSize);
  if (ppSize == 0) return raw;
  raw->preparsedBytes.resize(ppSize);
  if (GetRawInputDeviceInfoW(handle, RIDI_PREPARSEDDATA, raw->preparsedBytes.data(), &ppSize) ==
      static_cast<UINT>(-1))
    return raw;
  PHIDP_PREPARSED_DATA pp = raw->preparsed();

  HIDP_CAPS caps{};
  if (HidP_GetCaps(pp, &caps) != HIDP_STATUS_SUCCESS) return raw;

  USHORT valueCount = caps.NumberInputValueCaps;
  std::vector<HIDP_VALUE_CAPS> values(valueCount);
  if (valueCount == 0 ||
      HidP_GetValueCaps(HidP_Input, values.data(), &valueCount, pp) != HIDP_STATUS_SUCCESS)
    return raw;
  values.resize(valueCount);

  std::map<USHORT, Device::Slot> slotsByLink;
  const HIDP_VALUE_CAPS* xCaps = nullptr;
  const HIDP_VALUE_CAPS* yCaps = nullptr;
  for (const HIDP_VALUE_CAPS& c : values) {
    if (covers(c, kPageGenericDesktop, kUsageX)) {
      Device::Slot& s = slotsByLink[c.LinkCollection];
      s.link = c.LinkCollection;
      s.xMin = c.LogicalMin;
      s.xMax = logicalMax(c);
      s.hasX = true;
      if (!xCaps) xCaps = &c;
    } else if (covers(c, kPageGenericDesktop, kUsageY)) {
      Device::Slot& s = slotsByLink[c.LinkCollection];
      s.link = c.LinkCollection;
      s.yMin = c.LogicalMin;
      s.yMax = logicalMax(c);
      s.hasY = true;
      if (!yCaps) yCaps = &c;
    } else if (covers(c, kPageDigitizer, kUsageContactCount)) {
      raw->info.hasContactCount = true;
      raw->contactCountLink = c.LinkCollection;
    }
  }
  for (const auto& [link, slot] : slotsByLink)
    if (slot.hasX && slot.hasY && slot.xMax > slot.xMin && slot.yMax > slot.yMin)
      raw->slots.push_back(slot);
  if (raw->slots.empty() || !xCaps || !yCaps) return raw;

  USHORT buttonCount = caps.NumberInputButtonCaps;
  std::vector<HIDP_BUTTON_CAPS> buttons(buttonCount);
  if (buttonCount > 0 &&
      HidP_GetButtonCaps(HidP_Input, buttons.data(), &buttonCount, pp) == HIDP_STATUS_SUCCESS) {
    buttons.resize(buttonCount);
    for (const HIDP_BUTTON_CAPS& b : buttons) {
      if (covers(b, kPageDigitizer, kUsageConfidence)) raw->info.hasConfidence = true;
      if (b.UsagePage == kPageButton && !raw->hasButton) {
        raw->hasButton = true;
        raw->buttonLink = b.LinkCollection;
      }
    }
  }
  raw->usageBuffer.resize(std::max<ULONG>(16, HidP_MaxUsageListLength(HidP_Input, kPageDigitizer, pp)));

  const Device::Slot& first = raw->slots.front();
  raw->info.logicalWidth = first.xMax - first.xMin;
  raw->info.logicalHeight = first.yMax - first.yMin;
  raw->info.fingerSlots = static_cast<int>(raw->slots.size());
  const double w = physicalExtentMm(*xCaps), h = physicalExtentMm(*yCaps);
  if (w > 0 && h > 0) {
    raw->info.size = {w, h};
    raw->info.sizeMeasured = true;
  } else {
    // No physical size in the descriptor: assume a typical pad width and
    // square logical units, which precision touchpads generally use.
    const double width = 105;
    const double height = std::clamp(width * raw->info.logicalHeight / raw->info.logicalWidth, 40.0, 120.0);
    raw->info.size = {width, height};
  }
  raw->usable = true;
  return raw;
}

const TouchpadInfo* TouchpadReader::info(HANDLE handle) {
  Device* d = device(handle);
  return d && d->usable ? &d->info : nullptr;
}

void TouchpadReader::forget(HANDLE handle) { devices_.erase(handle); }

TouchpadReader::Input TouchpadReader::onRawInput(HRAWINPUT input, const FrameHandler& handler) {
  UINT size = 0;
  if (GetRawInputData(input, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0)
    return Input::Other;
  if (buffer_.size() < size) buffer_.resize(size);
  if (GetRawInputData(input, RID_INPUT, buffer_.data(), &size, sizeof(RAWINPUTHEADER)) ==
      static_cast<UINT>(-1))
    return Input::Other;
  const RAWINPUT* ri = reinterpret_cast<const RAWINPUT*>(buffer_.data());
  if (ri->header.dwType == RIM_TYPEKEYBOARD) {
    // Keys sent by programs (including touchi's own) have no device.
    const RAWKEYBOARD& k = ri->data.keyboard;
    const bool typed = ri->header.hDevice != nullptr && !(k.Flags & RI_KEY_BREAK) &&
                       !isModifierKey(k.VKey);
    return typed ? Input::KeyPress : Input::Other;
  }
  if (ri->header.dwType != RIM_TYPEHID) return Input::Other;
  Device* d = device(ri->header.hDevice);
  if (!d || !d->usable) return Input::Other;

  PHIDP_PREPARSED_DATA pp = d->preparsed();
  const DWORD reportSize = ri->data.hid.dwSizeHid;
  for (DWORD i = 0; i < ri->data.hid.dwCount; ++i) {
    PCHAR report = reinterpret_cast<PCHAR>(const_cast<BYTE*>(ri->data.hid.bRawData) + i * reportSize);

    ULONG count = 0;
    bool continuation = false;
    if (d->info.hasContactCount) {
      if (HidP_GetUsageValue(HidP_Input, kPageDigitizer, d->contactCountLink, kUsageContactCount,
                             &count, pp, report, reportSize) != HIDP_STATUS_SUCCESS)
        continue;  // some other report from this device
      continuation = count == 0 && d->received < d->expected;
    } else {
      count = static_cast<ULONG>(d->slots.size());
    }
    if (!continuation) {
      d->pending.contacts.clear();  // keeps its capacity: no allocation per frame
      d->pending.button = false;
      d->expected = count;
      d->received = 0;
    }

    if (d->hasButton) {
      USAGE pressed[8];
      ULONG n = 8;
      if (HidP_GetUsages(HidP_Input, kPageButton, d->buttonLink, pressed, &n, pp, report,
                         reportSize) == HIDP_STATUS_SUCCESS &&
          n > 0)
        d->pending.button = true;
    }

    for (const Device::Slot& slot : d->slots) {
      if (d->received >= d->expected) break;
      ++d->received;

      ULONG n = static_cast<ULONG>(d->usageBuffer.size());
      bool tip = false, confident = !d->info.hasConfidence;
      if (HidP_GetUsages(HidP_Input, kPageDigitizer, slot.link, d->usageBuffer.data(), &n, pp,
                         report, reportSize) == HIDP_STATUS_SUCCESS) {
        for (ULONG u = 0; u < n; ++u) {
          if (d->usageBuffer[u] == kUsageTipSwitch) tip = true;
          if (d->usageBuffer[u] == kUsageConfidence) confident = true;
        }
      }
      if (!tip) continue;  // lifted

      ULONG id = 0, x = 0, y = 0;
      HidP_GetUsageValue(HidP_Input, kPageDigitizer, slot.link, kUsageContactId, &id, pp, report,
                         reportSize);
      if (HidP_GetUsageValue(HidP_Input, kPageGenericDesktop, slot.link, kUsageX, &x, pp, report,
                             reportSize) != HIDP_STATUS_SUCCESS ||
          HidP_GetUsageValue(HidP_Input, kPageGenericDesktop, slot.link, kUsageY, &y, pp, report,
                             reportSize) != HIDP_STATUS_SUCCESS)
        continue;

      const double fx = (double(LONG(x)) - slot.xMin) / double(slot.xMax - slot.xMin);
      const double fy = (double(LONG(y)) - slot.yMin) / double(slot.yMax - slot.yMin);
      Contact c;
      c.id = id;
      c.x = std::clamp(fx, 0.0, 1.0) * d->info.size.width;
      c.y = std::clamp(fy, 0.0, 1.0) * d->info.size.height;
      c.palm = !confident;  // the gesture engine decides what to do with palms
      d->pending.contacts.push_back(c);
    }

    if (d->received >= d->expected) {
      handler(d->info, d->pending);
      d->expected = d->received = 0;
    }
  }
  return Input::Touchpad;
}

}  // namespace touchi
