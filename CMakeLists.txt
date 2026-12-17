cmake_minimum_required(VERSION 3.20)
project(touchi VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra)
elseif(MSVC)
  add_compile_options(/W4 /utf-8)
endif()

# Platform-independent gesture engine and settings: no OS headers in here.
add_library(touchi_core STATIC
  src/core/settings.cpp
  src/core/gesture.cpp)
target_include_directories(touchi_core PUBLIC src)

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
    taskschd windowscodecs gdiplus comctl32 comdlg32 shcore shell32 user32 gdi32 advapi32)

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
    target_link_options(touchi PRIVATE -municode -static)
    target_link_options(touchi-diag PRIVATE -municode -static)
    target_link_options(gesture_tests PRIVATE -static)
  endif()

  # ---- Release files, in build/dist:
  #   cmake --build build --target dist       both of the below
  #   cmake --build build --target portable   touchi-<version>-portable.zip
  #   cmake --build build --target installer  touchi-setup-<version>.exe (needs Inno Setup 6.7+)
  set(TOUCHI_PUBLISHER "" CACHE STRING "Publisher shown in Settings > Apps (optional)")
  set(TOUCHI_URL "" CACHE STRING "Project web page, e.g. the GitHub repository (optional)")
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
endif()
