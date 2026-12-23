cmake_minimum_required(VERSION 3.20)
project(touchi VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra)
  # Lets release builds drop code nothing uses (see the link options below).
  add_compile_options($<$<CONFIG:Release>:-ffunction-sections> $<$<CONFIG:Release>:-fdata-sections>)
elseif(MSVC)
  add_compile_options(/W4 /utf-8)
endif()

# Platform-independent gesture engine, settings and Linux event parsing: no OS headers in here.
add_library(touchi_core STATIC
  src/core/settings.cpp
  src/core/gesture.cpp
  src/core/gesture_actions.cpp
  src/core/mt_parser.cpp
  src/core/scroll_coaster.cpp)
target_include_directories(touchi_core PUBLIC src)

# Shown in Windows' Settings > Apps and in the Linux packages; both optional.
set(TOUCHI_PUBLISHER "" CACHE STRING "Publisher, e.g. the GitHub account")
set(TOUCHI_URL "" CACHE STRING "Project web page, e.g. the GitHub repository")

enable_testing()
add_executable(gesture_tests tests/gesture_tests.cpp)
target_link_libraries(gesture_tests PRIVATE touchi_core)
add_test(NAME gesture_tests COMMAND gesture_tests)

if(WIN32)
  enable_language(RC)

  add_library(touchi_win STATIC
    src/win/actions.cpp
    src/win/autostart.cpp
    src/win/brightness.cpp
    src/win/foreground.cpp
    src/win/input_service.cpp
    src/win/keys.cpp
    src/win/osd.cpp
    src/win/pointer_guard.cpp
    src/win/popup_render.cpp
    src/win/settings_window.cpp
    src/win/theme.cpp
    src/win/touchpad.cpp
    src/win/tray.cpp
    src/win/ui/canvas.cpp
    src/win/ui/widgets.cpp
    src/win/volume.cpp)
  target_compile_definitions(touchi_win PUBLIC
    UNICODE _UNICODE NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00
    TOUCHI_VERSION="${PROJECT_VERSION}")
  target_link_libraries(touchi_win PUBLIC
    touchi_core hid setupapi ole32 oleaut32 uuid wbemuuid dxva2 dwmapi d2d1 dwrite
    taskschd windowscodecs gdiplus comctl32 comdlg32 shcore shell32 user32 gdi32 advapi32 version)

  configure_file(res/version.h.in ${CMAKE_BINARY_DIR}/generated/version.h @ONLY)
  add_executable(touchi WIN32 src/win/main.cpp res/app.rc)
  target_link_libraries(touchi PRIVATE touchi_win)
  # Lets windres find app.manifest and the generated version.h.
  target_include_directories(touchi PRIVATE res ${CMAKE_BINARY_DIR}/generated)

  # Console tool: lists touchpads, prints live contacts, previews the on-screen indicator.
  add_executable(touchi-diag src/win/diag_main.cpp)
  target_link_libraries(touchi-diag PRIVATE touchi_win)

  if(MINGW)
    # wWinMain/wmain entry points, and a single self-contained .exe with no MinGW DLLs.
    # Release builds also leave out unused code and the symbol table: a smaller
    # file that loads faster.
    set(SLIM $<$<CONFIG:Release>:-s> $<$<CONFIG:Release>:-Wl,--gc-sections>)
    target_link_options(touchi PRIVATE -municode -static ${SLIM})
    target_link_options(touchi-diag PRIVATE -municode -static ${SLIM})
    target_link_options(gesture_tests PRIVATE -static)
  endif()

  # ---- Release files, in build/dist:
  #   cmake --build build --target dist       both of the below
  #   cmake --build build --target portable   touchi-<version>-portable.zip
  #   cmake --build build --target installer  touchi-setup-<version>.exe (needs Inno Setup 6.7+)
  set(DIST_DIR ${CMAKE_BINARY_DIR}/dist)

  # Portable: the .exe with an empty settings.ini beside it, which keeps the
  # settings in that folder instead of %APPDATA%.
  set(PORTABLE_STAGE ${CMAKE_BINARY_DIR}/portable)
  add_custom_target(portable
    COMMAND ${CMAKE_COMMAND} -E rm -rf ${PORTABLE_STAGE}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${PORTABLE_STAGE} ${DIST_DIR}
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:touchi> ${PORTABLE_STAGE}/touchi.exe
    COMMAND ${CMAKE_COMMAND} -E touch ${PORTABLE_STAGE}/settings.ini
    COMMAND ${CMAKE_COMMAND} -E chdir ${PORTABLE_STAGE}
            ${CMAKE_COMMAND} -E tar cf ${DIST_DIR}/touchi-${PROJECT_VERSION}-portable.zip
            --format=zip touchi.exe settings.ini
    DEPENDS touchi
    COMMENT "Packing touchi-${PROJECT_VERSION}-portable.zip")

  set(PF86 "ProgramFiles(x86)")
  find_program(ISCC_EXECUTABLE ISCC
    PATHS "$ENV{LOCALAPPDATA}/Programs/Inno Setup 6" "$ENV{ProgramFiles}/Inno Setup 6"
          "$ENV{${PF86}}/Inno Setup 6")
  if(ISCC_EXECUTABLE)
    set(ART_DIR ${CMAKE_BINARY_DIR}/installer-art)
    set(ISCC_DEFINES /DAppVersion=${PROJECT_VERSION} /DAppExe=$<TARGET_FILE:touchi> /DArtDir=${ART_DIR})
    if(TOUCHI_PUBLISHER)
      list(APPEND ISCC_DEFINES "/DAppPublisher=${TOUCHI_PUBLISHER}")
    endif()
    if(TOUCHI_URL)
      list(APPEND ISCC_DEFINES "/DAppURL=${TOUCHI_URL}")
    endif()
    add_custom_target(installer
      COMMAND touchi-diag installer-art ${ART_DIR}
      COMMAND ${ISCC_EXECUTABLE} /Q ${ISCC_DEFINES} /O${DIST_DIR} ${CMAKE_SOURCE_DIR}/installer/touchi.iss
      DEPENDS touchi touchi-diag
      COMMENT "Building touchi-setup-${PROJECT_VERSION}.exe"
      VERBATIM)
    add_custom_target(dist DEPENDS portable installer)
  else()
    message(STATUS "Inno Setup not found: the installer target is unavailable")
    add_custom_target(dist DEPENDS portable)
  endif()
elseif(UNIX AND NOT APPLE)
  # Linux: a background program that reads the touchpad through evdev and
  # presses keys through a virtual keyboard. No dependencies beyond the kernel
  # headers. See the README's Linux section.
  add_executable(touchi
    src/linux/main.cpp
    src/linux/evdev_device.cpp
    src/linux/virtual_keyboard.cpp)
  target_link_libraries(touchi PRIVATE touchi_core)
  target_compile_definitions(touchi PRIVATE TOUCHI_VERSION="${PROJECT_VERSION}")
  target_link_options(touchi PRIVATE $<$<CONFIG:Release>:-Wl,--gc-sections>)
  # Release packages carry their own C++ runtime, so one build runs on older
  # distributions too; only the C library comes from the system.
  option(TOUCHI_STATIC_RUNTIME "Link libstdc++ and libgcc statically" OFF)
  if(TOUCHI_STATIC_RUNTIME)
    target_link_options(touchi PRIVATE -static-libstdc++ -static-libgcc)
  endif()

  # Plays touches on a virtual touchpad, for the end-to-end test (tests/linux/e2e.sh).
  add_executable(fake_input tests/linux/fake_input.cpp)

  include(GNUInstallDirs)
  install(TARGETS touchi RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  # udev only reads rules from /etc and /usr/lib, whatever the install prefix,
  # so a plain install puts it in /etc. Packages, which install to /usr, use
  # lib/udev/rules.d: relative paths are under the prefix.
  set(TOUCHI_UDEV_RULES_DIR "/etc/udev/rules.d" CACHE STRING "Where the udev rule goes")
  install(FILES packaging/linux/70-touchi.rules DESTINATION ${TOUCHI_UDEV_RULES_DIR})
  set(TOUCHI_BIN "${CMAKE_INSTALL_FULL_BINDIR}/touchi")
  configure_file(packaging/linux/touchi.service.in ${CMAKE_BINARY_DIR}/touchi.service @ONLY)
  install(FILES ${CMAKE_BINARY_DIR}/touchi.service DESTINATION lib/systemd/user)
  install(FILES README.md LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR})

  # ---- Packages: cpack -G "DEB;RPM;TGZ" in the build folder. Configure with
  #   -DCMAKE_INSTALL_PREFIX=/usr -DTOUCHI_UDEV_RULES_DIR=lib/udev/rules.d
  # as the release workflow does, so the files land where packages put them.
  set(CPACK_PACKAGE_NAME touchi)
  set(CPACK_PACKAGE_VENDOR "${TOUCHI_PUBLISHER}")
  set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Edge gestures for any touchpad")
  set(CPACK_PACKAGE_DESCRIPTION
      "Slide along an edge of the touchpad to change the volume or brightness, seek, scroll, "
      "switch tabs, apps or desktops, or press your own keys. Runs as a systemd user service.")
  set(CPACK_PACKAGE_HOMEPAGE_URL "${TOUCHI_URL}")
  set(CPACK_PACKAGE_CONTACT "${TOUCHI_PUBLISHER}")
  set(CPACK_RESOURCE_FILE_LICENSE ${CMAKE_SOURCE_DIR}/LICENSE)
  set(CPACK_PACKAGING_INSTALL_PREFIX ${CMAKE_INSTALL_PREFIX})
  set(CPACK_STRIP_FILES ON)
  set(CPACK_PACKAGE_FILE_NAME touchi-${PROJECT_VERSION}-linux-x86_64)
  # The .tar.gz holds usr/..., to unpack with: sudo tar -C / -xzf <file>
  set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
  if(NOT CPACK_PACKAGE_CONTACT)
    set(CPACK_PACKAGE_CONTACT "touchi")
  endif()
  set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
  set(CPACK_DEBIAN_PACKAGE_SECTION utils)
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA ${CMAKE_SOURCE_DIR}/packaging/linux/postinst)
  set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
  set(CPACK_RPM_PACKAGE_LICENSE MIT)
  set(CPACK_RPM_PACKAGE_GROUP "Applications/System")
  set(CPACK_RPM_POST_INSTALL_SCRIPT_FILE ${CMAKE_SOURCE_DIR}/packaging/linux/postinst)
  # Folders every system already has stay out of the package's file list.
  set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
      /usr/lib/udev /usr/lib/udev/rules.d /usr/lib/systemd /usr/lib/systemd/user)
  include(CPack)
endif()
