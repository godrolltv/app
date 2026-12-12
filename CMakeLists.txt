cmake_minimum_required(VERSION 3.16)

project(GodrollLauncher VERSION 1.7.5 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Qt packages
# Qt 6.10.1 can dereference a null GPU channel manager at WebEngine startup
# (QTBUG-142720). Keep local and release builds on the fixed runtime.
find_package(Qt6 6.10.2 REQUIRED COMPONENTS Core Quick Network Widgets Concurrent WebEngineWidgets)

if(MSVC)
    add_compile_options(/utf-8)
endif()

qt_standard_project_setup()

# Pass version to C++ code
add_definitions(-DAPP_VERSION="${PROJECT_VERSION}")

# Set Qt policies
if(POLICY CMP0071)
  cmake_policy(SET CMP0071 NEW)
endif()

qt_policy(SET QTP0001 NEW)

# Source files
set(SOURCES
    src/main.cpp
    src/destinymonitor.cpp
    src/weaponsearchmodel.cpp
    src/globalhotkey.cpp
    src/appwindowcontroller.cpp
    src/embeddedbrowserwindow.cpp
    src/browserprocess.cpp
    src/browsertitlebar.cpp
    src/browserlauncher.cpp
    src/weaponloader.cpp
    src/trayicon.cpp
    src/updatechecker.cpp
    src/manifestchecker.cpp
)

set(HEADERS
    src/focustrace.h
    src/destinymonitor.h
    src/launchersettings.h
    src/weaponsearchmodel.h
    src/globalhotkey.h
    src/appwindowcontroller.h
    src/embeddedbrowserwindow.h
    src/browserprocess.h
    src/browsertitlebar.h
    src/browserlauncher.h
    src/weaponloader.h
    src/trayicon.h
    src/seasonmapping.h
    src/championpresentation.h
    src/updatechecker.h
    src/manifestchecker.h
)

# Windows icon and version resource
if(WIN32)
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/app.rc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/app.rc"
        @ONLY
    )
    set(APP_ICON_RESOURCE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
endif()

qt_add_executable(GodrollLauncher
    ${SOURCES}
    ${HEADERS}
    ${APP_ICON_RESOURCE}
)

qt_add_qml_module(GodrollLauncher
    URI GodrollLauncher
    VERSION 1.0
    QML_FILES
        qml/main.qml
        qml/SearchWindow.qml
        qml/WeaponItem.qml
        qml/UpdateDialog.qml
        qml/UpdateErrorDialog.qml
        qml/ShortcutDialog.qml
        qml/SettingsPage.qml
        qml/SettingsDialog.qml
    RESOURCES
        resources/logo.svg
        resources/close-icon.svg
        resources/lock-icon.svg
        resources/unlock-icon.svg
        resources/lucide/arrow-left.svg
        resources/lucide/arrow-right.svg
        resources/lucide/rotate-cw.svg
        resources/lucide/x.svg
        resources/lucide/square.svg
        resources/lucide/pin.svg
        resources/lucide/pin-off.svg
        resources/lucide/scissors.svg
        resources/lucide/copy.svg
        resources/lucide/clipboard-paste.svg
        resources/lucide/undo-2.svg
        resources/lucide/redo-2.svg
        resources/lucide/square-dashed.svg
        resources/lucide/external-link.svg
        resources/lucide/link.svg
        resources/lucide/download.svg
        resources/lucide/image.svg
        resources/lucide/volume-2.svg
        resources/lucide/play.svg
        resources/lucide/repeat.svg
        resources/lucide/settings-2.svg
        resources/lucide/maximize.svg
        resources/lucide/code.svg
        resources/lucide/LICENSE
        resources/search-icon.svg
        resources/accelerated-assault.png
        resources/champion-barrier.svg
        resources/champion-overload.svg
        resources/champion-unstoppable.svg
        resources/fonts/SpaceGrotesk.ttf
)

target_link_libraries(GodrollLauncher PRIVATE
    Qt6::Core
    Qt6::Quick
    Qt6::Network
    Qt6::Widgets
    Qt6::Concurrent
    Qt6::WebEngineWidgets
)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)

    qt_add_executable(GodrollLauncherTests
        tests/anti_champion_tests.cpp
        src/weaponsearchmodel.cpp
        src/weaponsearchmodel.h
        src/weaponloader.cpp
        src/weaponloader.h
        src/championpresentation.h
    )
    target_include_directories(GodrollLauncherTests PRIVATE src)
    target_link_libraries(GodrollLauncherTests PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Network
        Qt6::Test
    )
    add_test(NAME anti_champion_contract COMMAND GodrollLauncherTests)

    qt_add_executable(GodrollNetworkTests
        tests/network_failure_tests.cpp
        src/weaponloader.cpp src/weaponloader.h
        src/weaponsearchmodel.cpp src/weaponsearchmodel.h
        src/updatechecker.cpp src/updatechecker.h
    )
    target_include_directories(GodrollNetworkTests PRIVATE src)
    target_link_libraries(GodrollNetworkTests PRIVATE
        Qt6::Core Qt6::Gui Qt6::Network Qt6::Concurrent Qt6::Test
    )
    add_test(NAME network_failure_handling COMMAND GodrollNetworkTests)

    qt_add_executable(GodrollEmbeddedBrowserTests
        tests/embedded_browser_tests.cpp
        src/embeddedbrowserwindow.cpp src/embeddedbrowserwindow.h
        src/browsertitlebar.cpp src/browsertitlebar.h
        src/appwindowcontroller.cpp src/appwindowcontroller.h
    )
    target_include_directories(GodrollEmbeddedBrowserTests PRIVATE src)
    target_link_libraries(GodrollEmbeddedBrowserTests PRIVATE
        Qt6::Core Qt6::Widgets Qt6::WebEngineWidgets Qt6::Network Qt6::Test
    )
    add_test(NAME embedded_browser_window COMMAND GodrollEmbeddedBrowserTests
        -o -,txt -o "${CMAKE_CURRENT_BINARY_DIR}/embedded-browser-results.txt,txt")
    qt_add_resources(GodrollEmbeddedBrowserTests browser_test_assets
        PREFIX "/qt/qml/GodrollLauncher"
        FILES resources/logo.svg resources/fonts/SpaceGrotesk.ttf
              resources/lucide/arrow-left.svg
              resources/lucide/arrow-right.svg
              resources/lucide/rotate-cw.svg
              resources/lucide/x.svg
              resources/lucide/square.svg
              resources/lucide/pin.svg
              resources/lucide/pin-off.svg
              resources/lucide/scissors.svg
              resources/lucide/copy.svg
              resources/lucide/clipboard-paste.svg
              resources/lucide/undo-2.svg
              resources/lucide/redo-2.svg
              resources/lucide/square-dashed.svg
              resources/lucide/external-link.svg
              resources/lucide/link.svg
              resources/lucide/download.svg
              resources/lucide/image.svg
              resources/lucide/volume-2.svg
              resources/lucide/play.svg
              resources/lucide/repeat.svg
              resources/lucide/settings-2.svg
              resources/lucide/maximize.svg
              resources/lucide/code.svg
    )
    get_target_property(qt_qmake_executable Qt6::qmake IMPORTED_LOCATION)
    execute_process(COMMAND "${qt_qmake_executable}" -query QT_INSTALL_PLUGINS
        OUTPUT_VARIABLE qt_test_plugin_directory OUTPUT_STRIP_TRAILING_WHITESPACE)
    set_tests_properties(embedded_browser_window PROPERTIES
        # windeployqt deploys qwindows, not qoffscreen. Tests must explicitly
        # use the matching SDK plugin even after the app has been deployed.
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORM_PLUGIN_PATH=${qt_test_plugin_directory}/platforms;QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu"
        TIMEOUT 30
    )

    qt_add_executable(GodrollSettingsTests
        tests/settings_tests.cpp
        src/destinymonitor.cpp src/destinymonitor.h
        src/weaponsearchmodel.cpp src/weaponsearchmodel.h
    )
    target_include_directories(GodrollSettingsTests PRIVATE src)
    target_link_libraries(GodrollSettingsTests PRIVATE Qt6::Core Qt6::Widgets Qt6::Quick Qt6::Test Qt6::Concurrent)
    add_test(NAME settings_and_browser_preferences COMMAND GodrollSettingsTests
        -o "${CMAKE_CURRENT_BINARY_DIR}/settings-test-results.txt,txt")
    set_tests_properties(settings_and_browser_preferences PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORM_PLUGIN_PATH=${qt_test_plugin_directory}/platforms;QT_QUICK_BACKEND=software"
        TIMEOUT 60
    )

    if(WIN32)
        qt_add_executable(GodrollAppWindowTests
            tests/app_window_tests.cpp
            src/globalhotkey.cpp src/globalhotkey.h
        )
        target_include_directories(GodrollAppWindowTests PRIVATE src)
        target_link_libraries(GodrollAppWindowTests PRIVATE
            Qt6::Core Qt6::Gui Qt6::Test shell32 ole32
        )
        add_test(NAME app_window_shortcut COMMAND GodrollAppWindowTests)
    endif()

    qt_add_executable(GodrollBrowserProcessTests
        tests/browser_process_tests.cpp
        src/browserprocess.cpp src/browserprocess.h
        src/embeddedbrowserwindow.cpp src/embeddedbrowserwindow.h
        src/browsertitlebar.cpp src/browsertitlebar.h
        src/appwindowcontroller.cpp src/appwindowcontroller.h
    )
    target_include_directories(GodrollBrowserProcessTests PRIVATE src)
    target_link_libraries(GodrollBrowserProcessTests PRIVATE
        Qt6::Core Qt6::Widgets Qt6::WebEngineWidgets Qt6::Network Qt6::Test)
    qt_add_resources(GodrollBrowserProcessTests browser_process_assets
        PREFIX "/qt/qml/GodrollLauncher"
        FILES resources/logo.svg resources/fonts/SpaceGrotesk.ttf
    )
    add_test(NAME browser_process_isolation COMMAND GodrollBrowserProcessTests)
    set_tests_properties(browser_process_isolation PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORM_PLUGIN_PATH=${qt_test_plugin_directory}/platforms;QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu"
        TIMEOUT 60
    )

    # Production constructors explicitly use NativeFormat; setDefaultFormat()
    # cannot isolate them. Compile every test with a temporary settings store.
    foreach(test_target IN ITEMS GodrollLauncherTests GodrollNetworkTests
            GodrollEmbeddedBrowserTests GodrollSettingsTests GodrollAppWindowTests GodrollBrowserProcessTests)
        if(TARGET ${test_target})
            target_compile_definitions(${test_target} PRIVATE GODROLL_TEST_SETTINGS)
            if(MSVC)
                target_sources(${test_target} PRIVATE resources/app.manifest)
            endif()
        endif()
    endforeach()
endif()

# macOS specific - link Carbon framework for global hotkeys
if(APPLE)
    target_link_libraries(GodrollLauncher PRIVATE
        "-framework Carbon"
        "-framework ApplicationServices"
    )
endif()

# Windows specific
if(WIN32)
    if(MSVC)
        target_sources(GodrollLauncher PRIVATE resources/app.manifest)
    endif()
    target_link_libraries(GodrollLauncher PRIVATE shell32 ole32)
    set_target_properties(GodrollLauncher PROPERTIES
        WIN32_EXECUTABLE TRUE
    )
endif()

# macOS specific
if(APPLE)
    set(MACOSX_BUNDLE_ICON_FILE AppIcon.icns)
    set(APP_ICON_MACOS "${CMAKE_CURRENT_SOURCE_DIR}/resources/AppIcon.icns")
    set_source_files_properties(${APP_ICON_MACOS} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    target_sources(GodrollLauncher PRIVATE ${APP_ICON_MACOS})
    
    set_target_properties(GodrollLauncher PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_GUI_IDENTIFIER "tv.godroll.launcher"
        MACOSX_BUNDLE_BUNDLE_NAME "Godroll Launcher"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/resources/Info.plist.in"
        MACOSX_BUNDLE_ICON_FILE "AppIcon.icns"
    )
endif()

# Install
install(TARGETS GodrollLauncher
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
