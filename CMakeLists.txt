cmake_minimum_required(VERSION 3.24)
project(cppterm VERSION 0.2.7 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Qt 6 Widgets UI with GPU (QOpenGLWidget + QPainter) or raster rendering.
# Cross-platform: Windows (MSYS2 UCRT64 / Qt online installer), Linux (qt6-base-dev), macOS (Homebrew qt).
find_package(Qt6 6.2 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets)
find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)
pkg_check_modules(SQLITE3 REQUIRED IMPORTED_TARGET sqlite3)
pkg_check_modules(LIBSSH2 REQUIRED IMPORTED_TARGET libssh2)

set(CPPTERM_PERSISTENCE_SOURCES
  src/persistence/vault.cpp
  src/persistence/vault_read.cpp
  src/persistence/vault_hosts.cpp
  src/persistence/vault_keys.cpp
  src/persistence/vault_content.cpp
  src/persistence/vault_workspace.cpp
  src/persistence/vault_sql.cpp
  src/persistence/vault_crypto.cpp
  src/persistence/credential_store.cpp
)

set(CPPTERM_SOURCES
  src/app/app.cpp
  src/models/model.cpp
  src/models/demo_seed.cpp
  src/models/demo_terminal.cpp
  src/ui/ui.cpp
  src/ui/icons.cpp
  src/app/actions.cpp
  src/app/live.cpp
  src/core/json.cpp
  src/core/text_util.cpp
  src/core/key_import.cpp
  src/core/updater.cpp
  ${CPPTERM_PERSISTENCE_SOURCES}
  src/core/vt.cpp
  src/core/ssh.cpp
  src/platform/qt/gfx_qt.cpp
  src/platform/qt/main_qt.cpp
  src/platform/qt/platform_qt.cpp
)
file(GLOB CPPTERM_UI_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/*.cpp")
list(APPEND CPPTERM_SOURCES ${CPPTERM_UI_SOURCES})
file(GLOB CPPTERM_HEADERS CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/models/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/persistence/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/app/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/core/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/qt/*.h")

if(WIN32)
  # Embed the app icon and version metadata in cppterm.exe so Explorer and Task Manager
  # show the CppTerm icon rather than the generic executable icon.
  enable_language(RC)
  file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/assets/branding/favicon.ico" CPPTERM_WIN_ICON)
  configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/cppterm.rc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/cppterm.rc"
    @ONLY)
  set(CPPTERM_WIN_RESOURCE "${CMAKE_CURRENT_BINARY_DIR}/cppterm.rc")
  set_source_files_properties("${CPPTERM_WIN_RESOURCE}" PROPERTIES
    OBJECT_DEPENDS "${CPPTERM_WIN_ICON}")
endif()

add_executable(cppterm ${CPPTERM_SOURCES} ${CPPTERM_HEADERS} ${CPPTERM_WIN_RESOURCE})
target_include_directories(cppterm PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(cppterm PRIVATE UNICODE _UNICODE NOMINMAX CPPTERM_VERSION="${PROJECT_VERSION}")
if(MSVC)
  target_compile_options(cppterm PRIVATE /utf-8)
else()
  target_compile_options(cppterm PRIVATE -ffunction-sections -fdata-sections)
endif()

target_link_libraries(cppterm PRIVATE
  Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets
  PkgConfig::SODIUM PkgConfig::SQLITE3 PkgConfig::LIBSSH2
  OpenSSL::Crypto ZLIB::ZLIB
)
if(WIN32)
  target_link_options(cppterm PRIVATE -mwindows -Wl,--gc-sections "$<$<CONFIG:Release>:-s>")
  target_link_libraries(cppterm PRIVATE ws2_32 bcrypt crypt32 advapi32 user32 dwmapi)
endif()
if(APPLE)
  set_target_properties(cppterm PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_BUNDLE_NAME "CppTerm"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.cppterm.app"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
endif()

option(CPPTERM_BUILD_TESTS "Build headless Qt test executables" ON)
if(CPPTERM_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/live_flow_test.cpp")
  set(CPPTERM_TEST_SOURCES ${CPPTERM_SOURCES})
  list(REMOVE_ITEM CPPTERM_TEST_SOURCES "src/platform/qt/main_qt.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/qt/main_qt.cpp")
  add_executable(live_flow_qt_test ${CPPTERM_TEST_SOURCES} tests/live_flow_test.cpp)
  target_include_directories(live_flow_qt_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(live_flow_qt_test PRIVATE UNICODE _UNICODE NOMINMAX CPPTERM_VERSION="${PROJECT_VERSION}")
  target_link_libraries(live_flow_qt_test PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets
    PkgConfig::SODIUM PkgConfig::SQLITE3 PkgConfig::LIBSSH2 OpenSSL::Crypto ZLIB::ZLIB
  )
  if(WIN32)
    target_link_libraries(live_flow_qt_test PRIVATE ws2_32 bcrypt crypt32 advapi32 user32 dwmapi)
  endif()
endif()

# GUI smoke test: drives a real QWidget / QOpenGLWidget window with Qt input events.
if(CPPTERM_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/qt_ui_test.cpp")
  find_package(Qt6 6.2 REQUIRED COMPONENTS Test)
  set(CPPTERM_GUI_TEST_SOURCES ${CPPTERM_SOURCES})
  list(REMOVE_ITEM CPPTERM_GUI_TEST_SOURCES "src/platform/qt/main_qt.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/qt/main_qt.cpp")
  add_executable(qt_ui_test ${CPPTERM_GUI_TEST_SOURCES} tests/qt_ui_test.cpp)
  target_include_directories(qt_ui_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(qt_ui_test PRIVATE UNICODE _UNICODE NOMINMAX CPPTERM_VERSION="${PROJECT_VERSION}")
  target_link_libraries(qt_ui_test PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Test
    PkgConfig::SODIUM PkgConfig::SQLITE3 PkgConfig::LIBSSH2 OpenSSL::Crypto ZLIB::ZLIB
  )
  if(WIN32)
    target_link_libraries(qt_ui_test PRIVATE ws2_32 bcrypt crypt32 advapi32 user32 dwmapi)
  endif()
  get_target_property(QT_TEST_LOCATION Qt6::Test IMPORTED_LOCATION_RELEASE)
  if(NOT QT_TEST_LOCATION)
    get_target_property(QT_TEST_LOCATION Qt6::Test IMPORTED_LOCATION)
  endif()
  if(QT_TEST_LOCATION)
    add_custom_command(TARGET qt_ui_test POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${QT_TEST_LOCATION}" "$<TARGET_FILE_DIR:qt_ui_test>/"
    )
  endif()
  add_custom_command(TARGET qt_ui_test POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:qt_ui_test>/assets"
  )
endif()

# Headless backend self-test (vault/crypto/keychain/VT/JSON/Ed25519 key generation); links QtCore only, no Qt UI.
if(CPPTERM_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/core_test.cpp")
  add_executable(core_test
    tests/core_test.cpp
    src/models/model.cpp
    src/models/demo_seed.cpp
    ${CPPTERM_PERSISTENCE_SOURCES}
    src/core/vt.cpp
    src/core/ssh.cpp
    src/core/json.cpp
    src/core/text_util.cpp
    src/core/updater.cpp
    )
  target_include_directories(core_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(core_test PRIVATE UNICODE _UNICODE NOMINMAX CPPTERM_VERSION="${PROJECT_VERSION}")
  target_link_libraries(core_test PRIVATE
    Qt6::Core PkgConfig::SODIUM PkgConfig::SQLITE3 PkgConfig::LIBSSH2 OpenSSL::Crypto ZLIB::ZLIB
  )
  if(WIN32)
    target_link_libraries(core_test PRIVATE ws2_32 bcrypt crypt32 advapi32 user32)
  endif()
endif()

# OpenSSH private key import parser/scanner self-test (QtCore only).
if(CPPTERM_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/key_import_test.cpp")
  add_executable(key_import_test
    tests/key_import_test.cpp
    src/core/key_import.cpp
  )
  target_include_directories(key_import_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(key_import_test PRIVATE UNICODE _UNICODE NOMINMAX CPPTERM_VERSION="${PROJECT_VERSION}")
  target_link_libraries(key_import_test PRIVATE Qt6::Core)
endif()

# Stage assets next to the binary (font files, branding icons). On macOS put them in the
# bundle's Resources directory (files under Contents/MacOS are treated as nested code by codesign).
if(APPLE)
  add_custom_command(TARGET cppterm POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:cppterm>/Resources/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_BUNDLE_CONTENT_DIR:cppterm>/Resources/assets"
  )
else()
  add_custom_command(TARGET cppterm POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:cppterm>/assets"
  )
endif()

# Windows: copy non-Qt runtime DLLs and let windeployqt assemble the Qt runtime when available.
if(WIN32 AND MINGW)
  find_program(WINDEPLOYQT_EXE NAMES windeployqt6 windeployqt HINTS "${Qt6_DIR}/../../../bin")
  if(WINDEPLOYQT_EXE)
    add_custom_command(TARGET cppterm POST_BUILD
      COMMAND "${WINDEPLOYQT_EXE}" --release --no-translations --no-system-d3d-compiler --no-opengl-sw --skip-plugin-types generic,imageformats,iconengines,networkinformation,tls "$<TARGET_FILE:cppterm>"
      COMMENT "Deploying Qt runtime next to cppterm.exe"
    )
  endif()
  # Copy the MinGW C/C++/pthread runtime that Qt DLLs and cppterm.exe import.
  get_target_property(QT_CORE_LOCATION Qt6::Core IMPORTED_LOCATION_RELEASE)
  if(NOT QT_CORE_LOCATION)
    get_target_property(QT_CORE_LOCATION Qt6::Core IMPORTED_LOCATION)
  endif()
  get_filename_component(QT_BIN_DIR "${QT_CORE_LOCATION}" DIRECTORY)
  foreach(rt_dll libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll)
    if(EXISTS "${QT_BIN_DIR}/${rt_dll}")
      add_custom_command(TARGET cppterm POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${QT_BIN_DIR}/${rt_dll}" "$<TARGET_FILE_DIR:cppterm>/${rt_dll}")
    endif()
  endforeach()
endif()
