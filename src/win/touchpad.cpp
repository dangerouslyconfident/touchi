#include "win/touchpad.hpp"

// clang-format off
#include <winternl.h>  // NTSTATUS, used by the HID headers
#include <hidsdi.h>
#include <hidpi.h>
// clang-format on

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cwctype>
#include <random>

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
constexpr USAGE kUsageWidth = 0x48;
constexpr USAGE kUsageHeight = 0x49;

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


// Millimetres per logical unit, from the descriptor's physical range; 0 if it doesn't say.
double mmPerUnit(const HIDP_VALUE_CAPS& c) {
  const double logical = double(logicalMax(c)) - double(c.LogicalMin);
  const double physical = double(c.PhysicalMax) - double(c.PhysicalMin);
  if (logical <= 0 || physical <= 0) return 0;
  int exponent = static_cast<int>(c.UnitsExp & 0xF);
  if (exponent >= 8) exponent -= 16;
  const double value = physical * std::pow(10.0, exponent);
  if (c.Units == 0x11) return value * 10.0 / logical;
  if (c.Units == 0x13) return value * 25.4 / logical;
  return 0;
}

// Where a field sits in a report: `size` bits starting `offset` bits in,
// counted from the low bit of the first byte, as HID packs them.
struct BitField {
  int offset = -1;
  int size = 0;

  bool valid() const { return offset >= 0 && size > 0; }
  ULONG read(const BYTE* report) const {
    const int first = offset / 8, last = (offset + size - 1) / 8;
    uint64_t v = 0;
    for (int i = last; i >= first; --i) v = v << 8 | report[i];
    v >>= offset % 8;
    return static_cast<ULONG>(size >= 32 ? v : v & ((1ull << size) - 1));
  }
};

// The descriptor never says where a field is, but HidP knows: write the field
// two ways through HidP and see which bits change. Exactly `size` adjacent
// bits must, or the field is left to HidP.
BitField diffField(const std::vector<CHAR>& a, const std::vector<CHAR>& b, int size) {
  int first = -1, last = -1, changed = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    const unsigned diff = static_cast<BYTE>(a[i] ^ b[i]);
    for (int bit = 0; bit < 8; ++bit) {
      if (!(diff >> bit & 1)) continue;
      const int at = static_cast<int>(i) * 8 + bit;
      if (first < 0) first = at;
      last = at;
      ++changed;
    }
  }
  if (first < 0 || changed != size || last - first + 1 != size) return {};
  return {first, size};
}

struct Probe {
  PHIDP_PREPARSED_DATA pp;
  UCHAR reportId;
  ULONG length;

  bool blank(std::vector<CHAR>& report) const {
    report.assign(length, 0);
    return HidP_InitializeReportForID(HidP_Input, reportId, pp, report.data(), length) ==
           HIDP_STATUS_SUCCESS;
  }
  BitField value(USAGE page, USHORT link, USAGE usage, USHORT bits) const {
    if (bits == 0 || bits > 32) return {};
    std::vector<CHAR> a, b;
    if (!blank(a) || !blank(b)) return {};
    const ULONG ones = bits >= 32 ? 0xFFFFFFFFul : (1ul << bits) - 1;
    if (HidP_SetUsageValue(HidP_Input, page, link, usage, 0, pp, a.data(), length) !=
            HIDP_STATUS_SUCCESS ||
        HidP_SetUsageValue(HidP_Input, page, link, usage, ones, pp, b.data(), length) !=
            HIDP_STATUS_SUCCESS)
      return {};
    return diffField(a, b, bits);
  }
  BitField button(USAGE page, USHORT link, USAGE usage) const {
    std::vector<CHAR> a, b;
    if (!blank(a) || !blank(b)) return {};
    USAGE u = usage;
    ULONG n = 1;
    if (HidP_SetUsages(HidP_Input, page, link, &u, &n, pp, b.data(), length) != HIDP_STATUS_SUCCESS)
      return {};
    return diffField(a, b, 1);
  }
};

}  // namespace

struct TouchpadReader::Device {
  TouchpadInfo info;
  bool usable = false;
  std::vector<BYTE> preparsedBytes;
  PHIDP_PREPARSED_DATA preparsed() {
    return reinterpret_cast<PHIDP_PREPARSED_DATA>(preparsedBytes.data());
  }

  struct Value {
    bool present = false;
    USHORT bits = 0;
    UCHAR reportId = 0;
    BitField at;  // fast path
  };
  struct Slot {
    USHORT link = 0;
    LONG xMin = 0, xMax = 0, yMin = 0, yMax = 0;
    Value x, y, id, width, height;
    double widthMm = 0, heightMm = 0;  // per unit
    BitField tip, confidence;          // fast path
  };
  std::vector<Slot> slots;  // one per finger collection, in report order
  USHORT contactCountLink = 0;
  Value contactCount;
  bool hasButton = false;
  USHORT buttonLink = 0;
  std::vector<USAGE> buttonUsages;  // fast path: each button's bit
  std::vector<BitField> buttonBits;
  std::vector<USAGE> usageBuffer;

  // The fast path reads fields straight out of the report at offsets found
  // once with HidP (see Probe). It's used only if it read 200 random reports
  // exactly as HidP does.
  bool fast = false;
  UCHAR reportId = 0;
  ULONG reportLength = 0;

  // Frame assembly: in hybrid mode one frame spans several reports, and only
  // the first carries the contact count.
  ULONG expected = 0;
  ULONG received = 0;
  TouchFrame pending;

  // One finger collection's state in a report.
  struct Reading {
    bool tip = false, confident = false;
    ULONG id = 0, x = 0, y = 0, width = 0, height = 0;
    bool ok = false;  // has a position
    bool operator==(const Reading&) const = default;
  };
  bool readCount(PCHAR report, ULONG size, ULONG& count);
  bool readCountFast(const BYTE* report, ULONG& count) const;
  bool readButton(PCHAR report, ULONG size);
  bool readButtonFast(const BYTE* report) const;
  Reading readSlot(const Slot& s, PCHAR report, ULONG size);
  Reading readSlotFast(const Slot& s, const BYTE* report) const;
  void setUpFastPath();
  bool fastPathAgrees();
};

bool TouchpadReader::Device::readCount(PCHAR report, ULONG size, ULONG& count) {
  return HidP_GetUsageValue(HidP_Input, kPageDigitizer, contactCountLink, kUsageContactCount,
                            &count, preparsed(), report, size) == HIDP_STATUS_SUCCESS;
}

bool TouchpadReader::Device::readCountFast(const BYTE* report, ULONG& count) const {
  if (reportId != 0 && report[0] != reportId) return false;
  count = contactCount.at.read(report);
  return true;
}

bool TouchpadReader::Device::readButton(PCHAR report, ULONG size) {
  USAGE pressed[8];
  ULONG n = 8;
  return HidP_GetUsages(HidP_Input, kPageButton, buttonLink, pressed, &n, preparsed(), report,
                        size) == HIDP_STATUS_SUCCESS &&
         n > 0;
}

bool TouchpadReader::Device::readButtonFast(const BYTE* report) const {
  for (const BitField& b : buttonBits)
    if (b.read(report)) return true;
  return false;
}

TouchpadReader::Device::Reading TouchpadReader::Device::readSlot(const Slot& s, PCHAR report,
                                                                 ULONG size) {
  PHIDP_PREPARSED_DATA pp = preparsed();
  Reading r;
  r.confident = !info.hasConfidence;
  ULONG n = static_cast<ULONG>(usageBuffer.size());
  if (HidP_GetUsages(HidP_Input, kPageDigitizer, s.link, usageBuffer.data(), &n, pp, report,
                     size) == HIDP_STATUS_SUCCESS) {
    for (ULONG u = 0; u < n; ++u) {
      if (usageBuffer[u] == kUsageTipSwitch) r.tip = true;
      if (usageBuffer[u] == kUsageConfidence) r.confident = true;
    }
  }
  HidP_GetUsageValue(HidP_Input, kPageDigitizer, s.link, kUsageContactId, &r.id, pp, report, size);
  r.ok = HidP_GetUsageValue(HidP_Input, kPageGenericDesktop, s.link, kUsageX, &r.x, pp, report,
                            size) == HIDP_STATUS_SUCCESS &&
         HidP_GetUsageValue(HidP_Input, kPageGenericDesktop, s.link, kUsageY, &r.y, pp, report,
                            size) == HIDP_STATUS_SUCCESS;
  if (s.width.present)
    HidP_GetUsageValue(HidP_Input, kPageDigitizer, s.link, kUsageWidth, &r.width, pp, report, size);
  if (s.height.present)
    HidP_GetUsageValue(HidP_Input, kPageDigitizer, s.link, kUsageHeight, &r.height, pp, report,
                       size);
  return r;
}

TouchpadReader::Device::Reading TouchpadReader::Device::readSlotFast(const Slot& s,
                                                                     const BYTE* report) const {
  Reading r;
  r.tip = s.tip.read(report) != 0;
  r.confident = info.hasConfidence ? s.confidence.read(report) != 0 : true;
  if (s.id.present) r.id = s.id.at.read(report);
  r.x = s.x.at.read(report);
  r.y = s.y.at.read(report);
  r.ok = true;
  if (s.width.present) r.width = s.width.at.read(report);
  if (s.height.present) r.height = s.height.at.read(report);
  return r;
}

void TouchpadReader::Device::setUpFastPath() {
  fast = false;
  PHIDP_PREPARSED_DATA pp = preparsed();
  HIDP_CAPS caps{};
  if (HidP_GetCaps(pp, &caps) != HIDP_STATUS_SUCCESS || caps.InputReportByteLength == 0) return;
  reportLength = caps.InputReportByteLength;
  reportId = slots.front().x.reportId;
  const Probe probe{pp, reportId, reportLength};

  // Everything must come in one report.
  auto sameReport = [&](const Value& v) { return !v.present || v.reportId == reportId; };
  if (info.hasContactCount) {
    if (!sameReport(contactCount)) return;
    contactCount.at = probe.value(kPageDigitizer, contactCountLink, kUsageContactCount,
                                  contactCount.bits);
    if (!contactCount.at.valid()) return;
  }
  for (Slot& s : slots) {
    for (Value* v : {&s.x, &s.y, &s.id, &s.width, &s.height})
      if (!sameReport(*v)) return;
    s.x.at = probe.value(kPageGenericDesktop, s.link, kUsageX, s.x.bits);
    s.y.at = probe.value(kPageGenericDesktop, s.link, kUsageY, s.y.bits);
    if (!s.x.at.valid() || !s.y.at.valid()) return;
    if (s.id.present && !(s.id.at = probe.value(kPageDigitizer, s.link, kUsageContactId, s.id.bits)).valid())
      return;
    if (s.width.present &&
        !(s.width.at = probe.value(kPageDigitizer, s.link, kUsageWidth, s.width.bits)).valid())
      return;
    if (s.height.present &&
        !(s.height.at = probe.value(kPageDigitizer, s.link, kUsageHeight, s.height.bits)).valid())
      return;
    s.tip = probe.button(kPageDigitizer, s.link, kUsageTipSwitch);
    if (!s.tip.valid()) return;
    if (info.hasConfidence) {
      s.confidence = probe.button(kPageDigitizer, s.link, kUsageConfidence);
      if (!s.confidence.valid()) return;
    }
  }
  buttonBits.clear();
  for (USAGE u : buttonUsages) {
    const BitField b = probe.button(kPageButton, buttonLink, u);
    if (!b.valid()) return;
    buttonBits.push_back(b);
  }
  fast = fastPathAgrees();
}

// Fills reports with random values through HidP and reads them back both ways.
bool TouchpadReader::Device::fastPathAgrees() {
  PHIDP_PREPARSED_DATA pp = preparsed();
  std::mt19937 random(12345);
  auto bits = [&](USHORT n) {
    return static_cast<ULONG>(random() & (n >= 32 ? 0xFFFFFFFFul : (1ul << n) - 1));
  };
  std::vector<CHAR> report(reportLength);
  for (int round = 0; round < 200; ++round) {
    if (HidP_InitializeReportForID(HidP_Input, reportId, pp, report.data(), reportLength) !=
        HIDP_STATUS_SUCCESS)
      return false;
    if (info.hasContactCount)
      HidP_SetUsageValue(HidP_Input, kPageDigitizer, contactCountLink, kUsageContactCount,
                         bits(contactCount.bits), pp, report.data(), reportLength);
    for (USAGE u : buttonUsages) {
      if (random() % 2) continue;
      USAGE usage = u;
      ULONG n = 1;
      HidP_SetUsages(HidP_Input, kPageButton, buttonLink, &usage, &n, pp, report.data(),
                     reportLength);
    }
    for (const Slot& s : slots) {
      auto set = [&](USAGE page, USAGE usage, const Value& v) {
        if (v.present)
          HidP_SetUsageValue(HidP_Input, page, s.link, usage, bits(v.bits), pp, report.data(),
                             reportLength);
      };
      set(kPageGenericDesktop, kUsageX, s.x);
      set(kPageGenericDesktop, kUsageY, s.y);
      set(kPageDigitizer, kUsageContactId, s.id);
      set(kPageDigitizer, kUsageWidth, s.width);
      set(kPageDigitizer, kUsageHeight, s.height);
      for (USAGE usage : {kUsageTipSwitch, kUsageConfidence}) {
        if (random() % 2 || (usage == kUsageConfidence && !info.hasConfidence)) continue;
        USAGE u = usage;
        ULONG n = 1;
        HidP_SetUsages(HidP_Input, kPageDigitizer, s.link, &u, &n, pp, report.data(), reportLength);
      }
    }
    const BYTE* bytes = reinterpret_cast<const BYTE*>(report.data());
    ULONG a = 0, b = 0;
    if (info.hasContactCount &&
        (!readCount(report.data(), reportLength, a) || !readCountFast(bytes, b) || a != b))
      return false;
    if (hasButton && readButton(report.data(), reportLength) != readButtonFast(bytes)) return false;
    for (const Slot& s : slots)
      if (!(readSlot(s, report.data(), reportLength) == readSlotFast(s, bytes))) return false;
  }
  return true;
}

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

  auto describe = [](Device::Value& v, const HIDP_VALUE_CAPS& c) {
    v.present = true;
    v.bits = c.BitSize;
    v.reportId = c.ReportID;
  };
  std::map<USHORT, Device::Slot> slotsByLink;
  const HIDP_VALUE_CAPS* xCaps = nullptr;
  const HIDP_VALUE_CAPS* yCaps = nullptr;
  for (const HIDP_VALUE_CAPS& c : values) {
    Device::Slot& s = slotsByLink[c.LinkCollection];
    s.link = c.LinkCollection;
    if (covers(c, kPageGenericDesktop, kUsageX)) {
      s.xMin = c.LogicalMin;
      s.xMax = logicalMax(c);
      describe(s.x, c);
      if (!xCaps) xCaps = &c;
    } else if (covers(c, kPageGenericDesktop, kUsageY)) {
      s.yMin = c.LogicalMin;
      s.yMax = logicalMax(c);
      describe(s.y, c);
      if (!yCaps) yCaps = &c;
    } else if (covers(c, kPageDigitizer, kUsageContactId)) {
      describe(s.id, c);
    } else if (covers(c, kPageDigitizer, kUsageWidth)) {
      describe(s.width, c);
      s.widthMm = mmPerUnit(c);
    } else if (covers(c, kPageDigitizer, kUsageHeight)) {
      describe(s.height, c);
      s.heightMm = mmPerUnit(c);
    } else if (covers(c, kPageDigitizer, kUsageContactCount)) {
      raw->info.hasContactCount = true;
      raw->contactCountLink = c.LinkCollection;
      describe(raw->contactCount, c);
    }
  }
  for (const auto& [link, slot] : slotsByLink)
    if (slot.x.present && slot.y.present && slot.xMax > slot.xMin && slot.yMax > slot.yMin)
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
        const USAGE lo = b.IsRange ? b.Range.UsageMin : b.NotRange.Usage;
        const USAGE hi = b.IsRange ? b.Range.UsageMax : b.NotRange.Usage;
        for (USAGE u = lo; u <= hi && raw->buttonUsages.size() < 8; ++u) raw->buttonUsages.push_back(u);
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
  // Contact sizes without their own physical units are in the X axis's units.
  const double xMm = raw->info.size.width / raw->info.logicalWidth;
  for (Device::Slot& s : raw->slots) {
    if (s.width.present && s.widthMm <= 0) s.widthMm = xMm;
    if (s.height.present && s.heightMm <= 0) s.heightMm = xMm;
    if (s.width.present || s.height.present) raw->info.hasContactSize = true;
  }
  raw->usable = true;
  raw->setUpFastPath();
  raw->info.fastPath = raw->fast;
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

  const DWORD reportSize = ri->data.hid.dwSizeHid;
  for (DWORD i = 0; i < ri->data.hid.dwCount; ++i) {
    BYTE* bytes = const_cast<BYTE*>(ri->data.hid.bRawData) + i * reportSize;
    decode(*d, bytes, reportSize, handler, false);
  }
  return Input::Touchpad;
}

void TouchpadReader::decode(Device& device, BYTE* bytes, ULONG reportSize,
                            const FrameHandler& handler, bool forceHidP) {
  Device* d = &device;
  PCHAR report = reinterpret_cast<PCHAR>(bytes);
  const bool fast = d->fast && !forceHidP && reportSize == d->reportLength;

  ULONG count = 0;
  bool continuation = false;
  if (d->info.hasContactCount) {
    const bool ok = fast ? d->readCountFast(bytes, count) : d->readCount(report, reportSize, count);
    if (!ok) return;  // some other report from this device
    continuation = count == 0 && d->received < d->expected;
  } else {
    if (fast && d->reportId != 0 && bytes[0] != d->reportId) return;
    count = static_cast<ULONG>(d->slots.size());
  }
  if (!continuation) {
    d->pending.contacts.clear();  // keeps its capacity: no allocation per frame
    d->pending.button = false;
    d->expected = count;
    d->received = 0;
  }

  if (d->hasButton && (fast ? d->readButtonFast(bytes) : d->readButton(report, reportSize)))
    d->pending.button = true;

  for (const Device::Slot& slot : d->slots) {
    if (d->received >= d->expected) break;
    ++d->received;
    const Device::Reading r = fast ? d->readSlotFast(slot, bytes) : d->readSlot(slot, report, reportSize);
    if (!r.tip || !r.ok) continue;  // lifted

    const double fx = (double(LONG(r.x)) - slot.xMin) / double(slot.xMax - slot.xMin);
    const double fy = (double(LONG(r.y)) - slot.yMin) / double(slot.yMax - slot.yMin);
    Contact c;
    c.id = r.id;
    c.x = std::clamp(fx, 0.0, 1.0) * d->info.size.width;
    c.y = std::clamp(fy, 0.0, 1.0) * d->info.size.height;
    c.palm = !r.confident;  // the gesture engine decides what to do with palms
    const double size = std::max(r.width * slot.widthMm, r.height * slot.heightMm);
    if (size < d->info.size.width) c.sizeMm = size;  // anything bigger is nonsense
    d->pending.contacts.push_back(c);
  }

  if (d->received >= d->expected) {
    handler(d->info, d->pending);
    d->expected = d->received = 0;
  }
}

bool TouchpadReader::benchmark(HANDLE handle, int frames, double& hidpNs, double& fastNs) {
  Device* d = device(handle);
  if (!d || !d->usable || !d->fast) return false;
  // One finger moving across the pad, as reports the device itself could send.
  PHIDP_PREPARSED_DATA pp = d->preparsed();
  std::vector<std::vector<CHAR>> reports;
  for (int i = 0; i < 256; ++i) {
    std::vector<CHAR> r(d->reportLength);
    if (HidP_InitializeReportForID(HidP_Input, d->reportId, pp, r.data(), d->reportLength) !=
        HIDP_STATUS_SUCCESS)
      return false;
    const Device::Slot& s = d->slots.front();
    if (d->info.hasContactCount)
      HidP_SetUsageValue(HidP_Input, kPageDigitizer, d->contactCountLink, kUsageContactCount, 1,
                         pp, r.data(), d->reportLength);
    HidP_SetUsageValue(HidP_Input, kPageGenericDesktop, s.link, kUsageX,
                       s.xMin + (s.xMax - s.xMin) * i / 256, pp, r.data(), d->reportLength);
    HidP_SetUsageValue(HidP_Input, kPageGenericDesktop, s.link, kUsageY,
                       s.yMin + (s.yMax - s.yMin) / 2, pp, r.data(), d->reportLength);
    for (USAGE usage : {kUsageTipSwitch, kUsageConfidence}) {
      USAGE u = usage;
      ULONG n = 1;
      HidP_SetUsages(HidP_Input, kPageDigitizer, s.link, &u, &n, pp, r.data(), d->reportLength);
    }
    reports.push_back(std::move(r));
  }
  LARGE_INTEGER freq, t0, t1, t2;
  QueryPerformanceFrequency(&freq);
  size_t seen = 0;
  const FrameHandler count = [&seen](const TouchpadInfo&, const TouchFrame& f) { seen += f.contacts.size(); };
  QueryPerformanceCounter(&t0);
  for (int i = 0; i < frames; ++i)
    decode(*d, reinterpret_cast<BYTE*>(reports[i % 256].data()), d->reportLength, count, true);
  QueryPerformanceCounter(&t1);
  for (int i = 0; i < frames; ++i)
    decode(*d, reinterpret_cast<BYTE*>(reports[i % 256].data()), d->reportLength, count, false);
  QueryPerformanceCounter(&t2);
  hidpNs = double(t1.QuadPart - t0.QuadPart) * 1e9 / double(freq.QuadPart) / frames;
  fastNs = double(t2.QuadPart - t1.QuadPart) * 1e9 / double(freq.QuadPart) / frames;
  d->expected = d->received = 0;
  return seen == static_cast<size_t>(frames) * 2;
}

}  // namespace touchi
