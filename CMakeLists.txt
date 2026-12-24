cmake_minimum_required(VERSION 3.24)
project(whatly LANGUAGES C CXX) # C for the bundled Monocypher

# Set the C++ standard
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Set version
set(PROJECT_VERSION 7.9.1)
set(PROJECT_DESCRIPTION "Feature rich WhatsApp web client based on Qt WebEngine")

# Get Git information
execute_process(
    COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE GIT_HASH
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)

execute_process(
    COMMAND git rev-parse --abbrev-ref HEAD
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE GIT_BRANCH
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)

string(TIMESTAMP BUILD_TIMESTAMP "%Y-%m-%d %H:%M:%S")

# Set Qt version - Require Qt 6.10 minimum by default.
#
# The floor is overridable (-DQT_VERSION_MINOR=9) so a packaging environment
# pinned to a slightly older Qt — notably the Flatpak KDE runtime — can still
# build. 6.8 is the true API floor (see the note below); 6.9 is what the Flatpak
# manifest targets. Do not lower it past 8.
set(QT_VERSION_MAJOR 6)
if (NOT DEFINED QT_VERSION_MINOR)
    set(QT_VERSION_MINOR 10)
endif()

# Set CMake policies
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Find required packages.
# Qt ${QT_VERSION_MAJOR}.${QT_VERSION_MINOR} is a hard floor for two independent reasons, so it cannot simply
# be lowered to match an older distro Qt:
#   * the code uses QWebEnginePermission / QWebEnginePage::permissionRequested,
#     which only exist from Qt 6.8;
#   * the bundled Chromium must be recent enough that WhatsApp Web does not
#     reject the client as an outdated browser (the User-Agent is derived from
#     it, so it always reports the truth).
# Several distros (Debian 13, Ubuntu 24.04, Linux Mint 22.x) still ship Qt 6.4,
# which is why this check fails for them — hence the explicit guidance below.
find_package(Qt${QT_VERSION_MAJOR} ${QT_VERSION_MAJOR}.${QT_VERSION_MINOR} QUIET COMPONENTS
    Core
    Gui
    Widgets
    WebEngineWidgets
    WebChannel
    Positioning
    Network
    Svg
)

if (NOT Qt${QT_VERSION_MAJOR}_FOUND)
    set(_qt_found_note "")
    if (Qt${QT_VERSION_MAJOR}_VERSION)
        set(_qt_found_note " (found ${Qt${QT_VERSION_MAJOR}_VERSION})")
    endif()
    message(FATAL_ERROR
        "Qt ${QT_VERSION_MAJOR}.${QT_VERSION_MINOR} or newer is required${_qt_found_note}.\n"
        "Many distributions still package Qt 6.4, which is too old: the code needs "
        "QWebEnginePermission (Qt 6.8+), and WhatsApp Web refuses to load in the "
        "older Chromium those builds bundle.\n"
        "Install a newer Qt (for example with the official Qt online installer, "
        "selecting the Qt WebEngine and Qt Positioning modules) and point CMake at "
        "it:\n"
        "    cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/Qt/6.10.0/gcc_64")
endif()

# Optional: without the Qt Linguist tools the .ts files cannot be compiled and
# the interface simply stays English, so a missing one must not fail the build.
# This is searched after the check above because a failed component search
# resets Qt${QT_VERSION_MAJOR}_FOUND.
find_package(Qt${QT_VERSION_MAJOR} QUIET COMPONENTS LinguistTools)

# libnotify-qt is a D-Bus (org.freedesktop.Notifications) client and is only
# used on Linux; other platforms fall back to QSystemTrayIcon notifications.
if (UNIX AND NOT APPLE)
    find_package(notify-qt${QT_VERSION_MAJOR} QUIET CONFIG)
    if (notify-qt${QT_VERSION_MAJOR}_FOUND)
        add_library(notify-qt ALIAS notify-qt${QT_VERSION_MAJOR})
    elseif (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/libnotify-qt/CMakeLists.txt")
        # The bundled submodule declares cmake_minimum_required(VERSION 4.0), but
        # as a subproject it only does find_package + add_subdirectory(src) and
        # returns — it uses nothing that actually needs 4.0. On the common CMake
        # 3.x (most distros, and the Flatpak KDE SDK) rewrite that one line down
        # to our own floor so packaging builds succeed; a system notify-qt still
        # takes precedence and skips the submodule entirely.
        if (CMAKE_VERSION VERSION_LESS 4.0)
            set(_ln "${CMAKE_CURRENT_SOURCE_DIR}/src/libnotify-qt/CMakeLists.txt")
            file(READ "${_ln}" _lncontent)
            string(REPLACE "cmake_minimum_required(VERSION 4.0)"
                           "cmake_minimum_required(VERSION 3.24)" _lnpatched
                           "${_lncontent}")
            if (NOT _lncontent STREQUAL _lnpatched)
                file(WRITE "${_ln}" "${_lnpatched}")
                message(STATUS
                    "Patched the libnotify-qt submodule to build on CMake ${CMAKE_VERSION}")
            endif()
        endif()
        add_subdirectory(src/libnotify-qt)
    else()
        message(FATAL_ERROR
            "notify-qt${QT_VERSION_MAJOR} package not found and the src/libnotify-qt submodule "
            "is missing.\n"
            "Please either install notify-qt${QT_VERSION_MAJOR} "
            "or initialize/update the src/libnotify-qt git submodule.")
    endif()
endif()

# The extra hardening flags are opt-out. A distribution builds with its own
# hardening policy and its own optimisation flags, and forcing these on top
# fights that — which is exactly what a Gentoo maintainer reported. Packagers
# can pass -DWHATLY_HARDENING=OFF to leave the toolchain's own flags in place;
# for a normal source build they stay on.
option(WHATLY_HARDENING "Add stack-protector/FORTIFY hardening compile flags" ON)

# A dogfood build is handed over to be tried, not shipped, so it carries every
# aid a report might need — which a Release build otherwise strips: the remote
# debugging port is opened for Debug builds only, and qDebug() is compiled out.
# Diagnosing what WhatsApp Web's own markup did then needs a second, different
# build, by which time the page may have moved on. OFF by default, so an
# installer built from this tree is unaffected.
#
# Never ship one. The port listens on 127.0.0.1 only, but any process on the
# machine can attach to it and drive the WhatsApp session, logged in, without
# asking. The value is cached: a build directory that had it ON keeps it until
# it is configured again with -DWHATLY_DOGFOOD=OFF.
option(WHATLY_DOGFOOD
    "Attach every debugging aid: remote debugging port and full log output" OFF)
if(WHATLY_DOGFOOD)
    message(WARNING "WHATLY_DOGFOOD is ON: this build opens Chromium's remote "
                    "debugging port on 127.0.0.1:9421, where any local process "
                    "can drive the WhatsApp session. Never ship it.")
endif()

# Compiler flags
if(MSVC)
    # Source files contain UTF-8 characters; MSVC needs to be told explicitly.
    add_compile_options(/utf-8)
else()
    if(WHATLY_HARDENING)
        add_compile_options(
            -fstack-protector-strong
            -fstack-clash-protection
            -D_FORTIFY_SOURCE=3
            -D_GLIBCXX_ASSERTIONS
        )

        # Architecture-specific hardening.
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64")
            add_compile_options(-mbranch-protection=standard)
        endif()
    endif()

    # Release and Debug specific flags
    add_compile_options($<$<CONFIG:Release>:-O2>)
    add_compile_options($<$<CONFIG:Debug>:-O1>)
endif()

if(NOT WHATLY_DOGFOOD)
    add_compile_options($<$<CONFIG:Release>:-DQT_NO_DEBUG_OUTPUT>)
endif()

# Installation prefix
if(NOT CMAKE_INSTALL_PREFIX)
    set(CMAKE_INSTALL_PREFIX /usr)
endif()

set(BINDIR ${CMAKE_INSTALL_PREFIX}/bin)
set(DATADIR ${CMAKE_INSTALL_PREFIX}/share)

# Main application source files
set(SOURCES
    src/about.cpp
    src/appimagesignature.cpp
    src/appprofile.cpp
    src/automatictheme.cpp
    src/common.cpp
    src/debuglog.cpp
    src/downloadmanagerwidget.cpp
    src/downloadwidget.cpp
    src/linkeddevicename.cpp
    src/mediastuck.cpp
    src/lock.cpp
    src/passlock.cpp
    src/main.cpp
    src/identicons.cpp
    src/mainwindow.cpp
    src/mainwindow_ai.cpp
    src/mainwindow_chattools.cpp
    src/mainwindow_detached.cpp
    src/mainwindow_grid.cpp
    src/mainwindow_messages.cpp
    src/mainwindow_notifications.cpp
    src/mainwindow_suspend.cpp
    src/mainwindow_theme.cpp
    src/mainwindow_unread.cpp
    src/mainwindow_update.cpp
    src/mainwindow_window.cpp
    src/settingswidget_ai.cpp
    src/settingswidget_appearance.cpp
    src/settingswidget_connections.cpp
    src/settingswidget_performance.cpp
    src/settingswidget_search.cpp
    src/settingswidget_spelling.cpp
    src/mainwindow_accounts.cpp
    src/mainwindow_lock.cpp
    src/mainwindow_tray.cpp
    src/mainwindow_webengine.cpp
    src/detachedaccountwindow.cpp
    src/accounttabbar.cpp
    src/lingertip.cpp
    src/permissiondialog.cpp
    src/rateapp.cpp
    src/settingswidget.cpp
    src/settingssearch.cpp
    src/sunclock.cpp
    src/theme.cpp
    src/utils.cpp
    src/webenginepage.cpp
    src/webenginenotifproxy.cpp
    src/webengineprofilemanager.cpp
    src/chattheme.cpp
    src/dictionaries.cpp
    src/dictionarybootstrap.cpp
    src/dictionarymanager.cpp
    src/dictionaryrows.cpp
    src/chatwallpaper.cpp
    src/customcss.cpp
    src/customjs.cpp
    src/diagnostics.cpp
    src/commandpalette.cpp
    src/updatechecker.cpp
    src/windowsupdate.cpp
    src/checkeddownload.cpp
    src/chatsearch.cpp
    src/portable.cpp
    src/transcriber.cpp
    src/voicenotes.cpp
    src/speechsettings.cpp
    src/storageinfo.cpp
    src/shortcuts.cpp
    src/backup.cpp
    src/sessionbackup.cpp
    src/screenlock.cpp
    src/quickreply.cpp
    src/focusmode.cpp
    src/hdmedia.cpp
    src/undosend.cpp
    src/translator.cpp
    src/chatexport.cpp
    src/notificationreply.cpp
    src/aiassistant.cpp
    src/ollama.cpp
    src/quickcompose.cpp
    src/cannedresponses.cpp
    src/globalshortcut.cpp
    src/mprisplayer.cpp
    src/imageannotator.cpp
    src/privacyblur.cpp
    src/chatliststrip.cpp
    src/performance.cpp
    src/trayicon.cpp
    src/dropattach.cpp
    src/chatnav.cpp
    src/dropresolve.cpp
    src/dropreader.cpp
    src/dropprogress.cpp
    src/notificationrules.cpp
    src/networkproxy.cpp
    src/autostart.cpp
    src/portalnotification.cpp
    src/setupwizard.cpp
    src/customtitlebar.cpp
    src/webfont.cpp
    src/mutedstatus.cpp
    src/messaging.cpp
    src/messagetemplates.cpp
    src/autoreply.cpp
    src/cloudapi.cpp
    src/localapi.cpp
    src/mcpserver.cpp
    src/chatreader.cpp
    src/linkcleaner.cpp
    src/mediafetch.cpp
    src/typingprobe.cpp
    src/accessibility.cpp
    src/awaitingreply.cpp
    src/unreadinbox.cpp
    src/messageevents.cpp
    src/bulkexport.cpp
    src/downloadfolders.cpp
    src/secretstore.cpp
    src/mediatest.cpp
    src/messageproposal.cpp
    src/safemode.cpp
    src/sealedfile.cpp
    src/waselectors.cpp
    src/monocypher/monocypher.c
    src/cloudwebhook.cpp
    src/scheduledmessages.cpp
    src/scheduledmessagesdialog.cpp
    src/webtweaks.cpp
    src/windowresizer.cpp
    src/webview.cpp
    src/widgets/elidedlabel/elidedlabel.cpp
    src/widgets/scrolltext/scrolltext.cpp
    src/widgets/MoreApps/moreapps.cpp
)

set(HEADERS
    src/about.h
    src/appimagesignature.h
    src/appprofile.h
    src/autolockeventfilter.h
    src/automatictheme.h
    src/common.h
    src/debuglog.h
    src/def.h
    src/downloadmanagerwidget.h
    src/downloadwidget.h
    src/linkeddevicename.h
    src/mediastuck.h
    src/lock.h
    src/passlock.h
    src/identicons.h
    src/mainwindow.h
    src/detachedaccountwindow.h
    src/accounttabbar.h
    src/lingertip.h
    src/notificationpopup.h
    src/permissiondialog.h
    src/rateapp.h
    src/requestinterceptor.h
    src/settingsmanager.h
    src/settingswidget.h
    src/settingssearch.h
    src/sunclock.hpp
    src/theme.h
    src/utils.h
    src/webenginepage.h
    src/webengineprofilemanager.h
    src/chattheme.h
    src/dictionaries.h
    src/dictionarybootstrap.h
    src/dictionarymanager.h
    src/dictionaryrows.h
    src/chatwallpaper.h
    src/customcss.h
    src/customjs.h
    src/diagnostics.h
    src/commandpalette.h
    src/updatechecker.h
    src/windowsupdate.h
    src/checkeddownload.h
    src/chatsearch.h
    src/portable.h
    src/transcriber.h
    src/voicenotes.h
    src/speechsettings.h
    src/storageinfo.h
    src/shortcuts.h
    src/backup.h
    src/sessionbackup.h
    src/screenlock.h
    src/quickreply.h
    src/focusmode.h
    src/hdmedia.h
    src/undosend.h
    src/translator.h
    src/chatexport.h
    src/notificationreply.h
    src/aiassistant.h
    src/ollama.h
    src/quickcompose.h
    src/cannedresponses.h
    src/privacyblur.h
    src/chatliststrip.h
    src/performance.h
    src/trayicon.h
    src/dropattach.h
    src/dropreader.h
    src/dropprogress.h
    src/notificationrules.h
    src/networkproxy.h
    src/autostart.h
    src/portalnotification.h
    src/setupwizard.h
    src/customtitlebar.h
    src/webfont.h
    src/mutedstatus.h
    src/messaging.h
    src/messagetemplates.h
    src/autoreply.h
    src/cloudapi.h
    src/localapi.h
    src/mcpserver.h
    src/chatreader.h
    src/linkcleaner.h
    src/mediafetch.h
    src/typingprobe.h
    src/accessibility.h
    src/awaitingreply.h
    src/unreadinbox.h
    src/messageevents.h
    src/bulkexport.h
    src/downloadfolders.h
    src/secretstore.h
    src/mediatest.h
    src/messageproposal.h
    src/safemode.h
    src/sealedfile.h
    src/waselectors.h
    src/cloudwebhook.h
    src/scheduledmessages.h
    src/scheduledmessagesdialog.h
    src/pagebridge.h
    src/webtweaks.h
    src/windowresizer.h
    src/webview.h
    src/webenginenotifproxy.h
    src/widgets/elidedlabel/elidedlabel.h
    src/widgets/scrolltext/scrolltext.h
    src/widgets/MoreApps/moreapps.h
)

set(UI_FILES
    src/about.ui
    src/automatictheme.ui
    src/certificateerrordialog.ui
    src/downloadmanagerwidget.ui
    src/downloadwidget.ui
    src/lock.ui
    src/passworddialog.ui
    src/permissiondialog.ui
    src/rateapp.ui
    src/settingswidget.ui
    src/widgets/MoreApps/moreapps.ui
)

set(RESOURCES
    src/icons.qrc
    src/scripts.qrc
    src/appimage.qrc
)

# SingleApplication library
set(SINGLEAPP_SOURCES
    src/singleapplication/singleapplication.cpp
    src/singleapplication/singleapplication_p.cpp
)

set(SINGLEAPP_HEADERS
    src/singleapplication/SingleApplication
    src/singleapplication/singleapplication.h
    src/singleapplication/singleapplication_p.h
)

# Create the main executable
add_executable(whatly
    ${SOURCES}
    ${HEADERS}
    ${UI_FILES}
    ${RESOURCES}
    ${SINGLEAPP_SOURCES}
    ${SINGLEAPP_HEADERS}
)

# Translations. The .ts files existed but were never compiled or loaded, so the
# tr() strings always fell back to English and the Italian translation shipped
# dead. Compile them to .qm and embed them, so main.cpp can load one for the
# system locale.
if (Qt${QT_VERSION_MAJOR}LinguistTools_FOUND)
    qt_add_translations(whatly
        TS_FILES
            src/i18n/af_ZA.ts
            src/i18n/am_ET.ts
            src/i18n/ar_SA.ts
            src/i18n/az_AZ.ts
            src/i18n/be_BY.ts
            src/i18n/bg_BG.ts
            src/i18n/bn_BD.ts
            src/i18n/bs_BA.ts
            src/i18n/ca_ES.ts
            src/i18n/cs_CZ.ts
            src/i18n/cy_GB.ts
            src/i18n/da_DK.ts
            src/i18n/de_DE.ts
            src/i18n/el_GR.ts
            src/i18n/en_GB.ts
            src/i18n/eo.ts
            src/i18n/es_ES.ts
            src/i18n/es_MX.ts
            src/i18n/et_EE.ts
            src/i18n/eu_ES.ts
            src/i18n/fa_IR.ts
            src/i18n/fi_FI.ts
            src/i18n/fil_PH.ts
            src/i18n/fr_CA.ts
            src/i18n/fr_FR.ts
            src/i18n/ga_IE.ts
            src/i18n/gd_GB.ts
            src/i18n/gl_ES.ts
            src/i18n/gu_IN.ts
            src/i18n/ha_NG.ts
            src/i18n/he_IL.ts
            src/i18n/hi_IN.ts
            src/i18n/hr_HR.ts
            src/i18n/hu_HU.ts
            src/i18n/hy_AM.ts
            src/i18n/id_ID.ts
            src/i18n/ig_NG.ts
            src/i18n/is_IS.ts
            src/i18n/it_IT.ts
            src/i18n/ja_JP.ts
            src/i18n/ka_GE.ts
            src/i18n/kk_KZ.ts
            src/i18n/km_KH.ts
            src/i18n/kn_IN.ts
            src/i18n/ko_KR.ts
            src/i18n/ky_KG.ts
            src/i18n/lb_LU.ts
            src/i18n/lo_LA.ts
            src/i18n/lt_LT.ts
            src/i18n/lv_LV.ts
            src/i18n/mk_MK.ts
            src/i18n/ml_IN.ts
            src/i18n/mn_MN.ts
            src/i18n/mr_IN.ts
            src/i18n/ms_MY.ts
            src/i18n/mt_MT.ts
            src/i18n/my_MM.ts
            src/i18n/nb_NO.ts
            src/i18n/ne_NP.ts
            src/i18n/nl_NL.ts
            src/i18n/om_ET.ts
            src/i18n/pa_IN.ts
            src/i18n/pl_PL.ts
            src/i18n/ps_AF.ts
            src/i18n/pt_BR.ts
            src/i18n/pt_PT.ts
            src/i18n/ro_RO.ts
            src/i18n/ru_RU.ts
            src/i18n/si_LK.ts
            src/i18n/sk_SK.ts
            src/i18n/sl_SI.ts
            src/i18n/so_SO.ts
            src/i18n/sq_AL.ts
            src/i18n/sr_RS.ts
            src/i18n/sv_SE.ts
            src/i18n/sw_KE.ts
            src/i18n/ta_IN.ts
            src/i18n/te_IN.ts
            src/i18n/tg_TJ.ts
            src/i18n/th_TH.ts
            src/i18n/tk_TM.ts
            src/i18n/tr_TR.ts
            src/i18n/uk_UA.ts
            src/i18n/ur_PK.ts
            src/i18n/uz_UZ.ts
            src/i18n/vi_VN.ts
            src/i18n/xh_ZA.ts
            src/i18n/yo_NG.ts
            src/i18n/zh_CN.ts
            src/i18n/zh_TW.ts
            src/i18n/zu_ZA.ts
        RESOURCE_PREFIX "/i18n"
    )
else()
    message(WARNING
        "Qt Linguist tools not found: translations will not be built and the "
        "interface will be English only. Install them (qt6-tools-dev on Debian "
        "and Ubuntu) to include the translations.")
endif()

# Include directories
target_include_directories(whatly PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/singleapplication
    ${CMAKE_CURRENT_SOURCE_DIR}/src/widgets/elidedlabel
    ${CMAKE_CURRENT_SOURCE_DIR}/src/widgets/scrolltext
    ${CMAKE_CURRENT_SOURCE_DIR}/src/widgets/MoreApps
    ${CMAKE_CURRENT_BINARY_DIR}
)

# Link libraries
# Speech recognition for the voice notes (src/whisper), on the two processor
# families it is bundled for.
if(CMAKE_SIZEOF_VOID_P EQUAL 8 AND
   CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    set(WHATLY_WHISPER_ARCH x86)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    set(WHATLY_WHISPER_ARCH arm)
endif()
option(WHATLY_TRANSCRIBE "Build the transcription of voice notes" ON)
if(WHATLY_TRANSCRIBE AND WHATLY_WHISPER_ARCH)
    add_subdirectory(src/whisper)
    add_library(whatly-speech INTERFACE)
    target_link_libraries(whatly-speech INTERFACE whatly-whisper)
    target_compile_definitions(whatly-speech INTERFACE WHATLY_TRANSCRIBE)
    target_link_libraries(whatly PRIVATE whatly-speech)
endif()

# Qt hands libOpenGL and libGLX to the linker and Whatly calls neither. Kept, they
# stop it from starting where libOpenGL is not installed.
if(UNIX AND NOT APPLE)
    target_link_options(whatly PRIVATE -Wl,--as-needed)
endif()

target_link_libraries(whatly PRIVATE
    Qt${QT_VERSION_MAJOR}::Core
    Qt${QT_VERSION_MAJOR}::Gui
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::WebEngineWidgets
    Qt${QT_VERSION_MAJOR}::WebChannel
    Qt${QT_VERSION_MAJOR}::Positioning
    Qt${QT_VERSION_MAJOR}::Network
    Qt${QT_VERSION_MAJOR}::Svg
)

# Linux-only libraries: D-Bus notifications and X11 (Caps Lock detection, and
# the X11-only global raise-window shortcut in globalshortcut.cpp — xcb is used
# to read the key events Qt delivers on the xcb platform).
# Qt DBus is needed directly to build the freedesktop "image-data" notification
# hint with the byte order the spec requires (see MainWindow::notificationImageHint).
if(UNIX AND NOT APPLE)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS DBus)
    target_link_libraries(whatly PRIVATE
        notify-qt
        X11
        xcb
        Qt${QT_VERSION_MAJOR}::DBus
    )
endif()

# Windows executable setup: GUI subsystem (no console) and icon/version resource
if(WIN32)
    string(REPLACE "." "," PROJECT_VERSION_RC ${PROJECT_VERSION})
    configure_file(dist/windows/whatly.rc.in ${CMAKE_CURRENT_BINARY_DIR}/whatly.rc @ONLY)
    target_sources(whatly PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/whatly.rc)
    target_link_libraries(whatly PRIVATE advapi32)
    set_target_properties(whatly PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# macOS: build a proper .app bundle. The icon (.icns) is optional — pass its path
# with -DWHATLY_MACOS_ICNS=/path/to/whatly.icns (the CI generates one from the
# app PNG). Everything else (notifications via the tray, no X11/D-Bus) already
# falls through the non-Linux code paths (issue #119).
if(APPLE)
    target_link_libraries(whatly PRIVATE "-framework Security" "-framework CoreFoundation")
endif()
if(APPLE)
    set_target_properties(whatly PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "Whatly"
        MACOSX_BUNDLE_GUI_IDENTIFIER "net.shakaran.whatly"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_COPYRIGHT "MIT — Ángel Guzmán Maeso"
    )
    if(WHATLY_MACOS_ICNS AND EXISTS "${WHATLY_MACOS_ICNS}")
        get_filename_component(_whatly_icns_name "${WHATLY_MACOS_ICNS}" NAME)
        set_source_files_properties("${WHATLY_MACOS_ICNS}" PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources")
        target_sources(whatly PRIVATE "${WHATLY_MACOS_ICNS}")
        set_target_properties(whatly PROPERTIES
            MACOSX_BUNDLE_ICON_FILE "${_whatly_icns_name}")
    endif()
endif()

# Define compiler definitions
# Appended to the startup line, to tell a one-off build apart from a release at a
# glance — e.g. -DWHATLY_BUILD_LABEL=" (drag-drop test 3)" while asking someone to
# retest something. Empty for a normal build, which then prints nothing extra.
set(WHATLY_BUILD_LABEL "" CACHE STRING
    "Text appended to the startup version line, to identify a test build")

target_compile_definitions(whatly PRIVATE
    QAPPLICATION_CLASS=QApplication
    QT_DEPRECATED_WARNINGS
    GIT_HASH="${GIT_HASH}"
    GIT_BRANCH="${GIT_BRANCH}"
    BUILD_TIMESTAMP="${BUILD_TIMESTAMP}"
    VERSIONSTR="${PROJECT_VERSION}"
    WHATLY_BUILD_LABEL="${WHATLY_BUILD_LABEL}"
    $<$<BOOL:${WHATLY_DOGFOOD}>:WHATLY_DOGFOOD>
)

# Check for WebEngine spellchecker support
# Note: This check is simplified; you may need to enhance it based on your build environment
message(STATUS "Qt6 WebEngine spellchecker support: enabled (required)")

# Install the executable
install(TARGETS whatly DESTINATION ${BINDIR})

# Linux-only installation files (freedesktop.org conventions)
if(UNIX AND NOT APPLE)

# Install desktop file
install(FILES dist/linux/net.shakaran.whatly.desktop
    DESTINATION ${DATADIR}/applications
)

# Install appdata file
install(FILES dist/linux/net.shakaran.whatly.appdata.xml
    DESTINATION ${DATADIR}/metainfo
)

# Install license
install(FILES LICENSE
    DESTINATION ${DATADIR}/licenses/whatly
)

# Install icons
install(FILES dist/linux/hicolor/16x16/apps/net.shakaran.whatly.png
    DESTINATION ${DATADIR}/icons/hicolor/16x16/apps
)
install(FILES dist/linux/hicolor/32x32/apps/net.shakaran.whatly.png
    DESTINATION ${DATADIR}/icons/hicolor/32x32/apps
)
install(FILES dist/linux/hicolor/64x64/apps/net.shakaran.whatly.png
    DESTINATION ${DATADIR}/icons/hicolor/64x64/apps
)
install(FILES dist/linux/hicolor/128x128/apps/net.shakaran.whatly.png
    DESTINATION ${DATADIR}/icons/hicolor/128x128/apps
)
install(FILES dist/linux/hicolor/256x256/apps/net.shakaran.whatly.png
    DESTINATION ${DATADIR}/icons/hicolor/256x256/apps
)
install(FILES dist/linux/hicolor/512x512/apps/net.shakaran.whatly.png
    DESTINATION ${DATADIR}/icons/hicolor/512x512/apps
)
install(FILES dist/linux/hicolor/scalable/apps/net.shakaran.whatly.svg
    DESTINATION ${DATADIR}/icons/hicolor/scalable/apps
)
install(FILES dist/linux/hicolor/symbolic/apps/net.shakaran.whatly-symbolic.svg
    DESTINATION ${DATADIR}/icons/hicolor/symbolic/apps
)

endif()

# ── Spell-check dictionaries ──────────────────────────────────────────────────
#
# Qt WebEngine's spell checker is Chromium's, and Chromium reads its own .bdic
# format — it cannot read hunspell's .dic/.aff at all. Pointing it at the system
# hunspell directory therefore finds nothing, which is exactly why the language
# dropdown was always empty and no word was ever underlined.
#
# The hunspell sources in src/dictionaries are converted here, once, with the
# tool Qt ships for it, and installed as .bdic. QTWEBENGINE_DICTIONARIES_PATH is
# pointed at the result at startup (see main.cpp).
option(WHATLY_SPELLCHECK "Build the spell-check dictionaries" ON)

# By default every hunspell dictionary in src/dictionaries is converted. Source
# distributions that only want a few can pass a ';'-separated list of language
# codes to build just those, e.g. -DWHATLY_DICTIONARIES="en_US;es_ES;fr_FR" — the
# names match the .dic basenames. Empty means "all" (issue #61).
set(WHATLY_DICTIONARIES "" CACHE STRING
    "Semicolon-separated list of dictionary basenames to build (empty = all)")

# Which of the built dictionaries to actually INSTALL into the package, as
# opposed to build. Defaults to NONE now that the 'dictionaries' release serves
# them for on-demand download (issue #46) and the app fetches the system
# language on first run (issue #110): a fresh install ships no dictionary at all
# and pulls the user's own language rather than a bundled en_US that is the right
# default for nobody in particular. Set to "" to bundle every built dictionary
# instead (e.g. an offline build), or to a semicolon-separated list of basenames
# to bundle just those. The full set is always built, so the manifest workflow is
# unaffected.
set(WHATLY_BUNDLE_DICTIONARIES "NONE" CACHE STRING
    "Dictionary basenames to install (empty = all built, NONE = none)")

if(WHATLY_SPELLCHECK)

find_program(QWEBENGINE_CONVERT_DICT
    NAMES qwebengine_convert_dict
    # Qt keeps this tool in libexec/ on Linux but in bin/ on Windows (and in the
    # bin/ of a macOS Qt install); Arch drops it straight in lib/qt6/. Without a
    # hint covering the layout the search finds nothing and the FATAL_ERROR below
    # stops the build outright.
    HINTS "${QT6_INSTALL_PREFIX}/libexec" "${QT6_INSTALL_PREFIX}/bin"
          "${QT6_INSTALL_PREFIX}/lib/qt6" "${QT6_INSTALL_PREFIX}/lib/qt6/libexec"
          /usr/lib/qt6 /usr/lib/qt6/libexec
          /usr/lib/x86_64-linux-gnu/qt6/libexec /usr/lib64/qt6/libexec
)

file(GLOB WHATLY_HUNSPELL_DICTS "${CMAKE_CURRENT_SOURCE_DIR}/src/dictionaries/*.dic")

# Optionally narrow the set to the languages requested via WHATLY_DICTIONARIES.
if(WHATLY_DICTIONARIES)
    set(_selected_dicts "")
    foreach(dict ${WHATLY_HUNSPELL_DICTS})
        get_filename_component(_dn "${dict}" NAME_WE)
        if("${_dn}" IN_LIST WHATLY_DICTIONARIES)
            list(APPEND _selected_dicts "${dict}")
        endif()
    endforeach()
    if(NOT _selected_dicts)
        message(FATAL_ERROR
            "WHATLY_DICTIONARIES=\"${WHATLY_DICTIONARIES}\" matched none of the "
            "dictionaries in src/dictionaries. Use the .dic basenames, e.g. en_US.")
    endif()
    set(WHATLY_HUNSPELL_DICTS ${_selected_dicts})
    message(STATUS "Building a subset of spell-check dictionaries: ${WHATLY_DICTIONARIES}")
endif()

if(NOT QWEBENGINE_CONVERT_DICT)
    # Not a warning to be ignored: without this tool there are no dictionaries,
    # and the spell checker silently does nothing. That is how it shipped broken.
    message(FATAL_ERROR
        "qwebengine_convert_dict was not found.\n"
        "It converts the hunspell dictionaries into the .bdic format Qt WebEngine "
        "requires; without it the spell checker cannot work at all.\n"
        "It ships with Qt WebEngine's dev tools:\n"
        "  Debian/Ubuntu:  sudo apt install qt6-webengine-dev-tools\n"
        "  Fedora:         sudo dnf install qt6-qtwebengine-devel\n"
        "  Arch:           sudo pacman -S qt6-webengine\n"
        "Or pass its location explicitly: -DQWEBENGINE_CONVERT_DICT=/path/to/qwebengine_convert_dict\n"
        "To build without a spell checker instead, pass -DWHATLY_SPELLCHECK=OFF."
    )
endif()

set(WHATLY_DICT_DIR "${CMAKE_CURRENT_BINARY_DIR}/qtwebengine_dictionaries")
file(MAKE_DIRECTORY "${WHATLY_DICT_DIR}")

set(WHATLY_BDICS "")
foreach(dict ${WHATLY_HUNSPELL_DICTS})
    get_filename_component(dict_name "${dict}" NAME_WE)
    set(bdic "${WHATLY_DICT_DIR}/${dict_name}.bdic")
    add_custom_command(
        OUTPUT "${bdic}"
        COMMAND "${QWEBENGINE_CONVERT_DICT}" "${dict}" "${bdic}"
        DEPENDS "${dict}" "${CMAKE_CURRENT_SOURCE_DIR}/src/dictionaries/${dict_name}.aff"
        COMMENT "Converting dictionary ${dict_name} to .bdic"
        VERBATIM
    )
    list(APPEND WHATLY_BDICS "${bdic}")
endforeach()

add_custom_target(whatly_dictionaries ALL DEPENDS ${WHATLY_BDICS})
add_dependencies(whatly whatly_dictionaries)

list(LENGTH WHATLY_BDICS WHATLY_DICT_COUNT)

if(UNIX AND NOT APPLE)
    if(WHATLY_BUNDLE_DICTIONARIES STREQUAL "")
        set(WHATLY_INSTALL_BDICS ${WHATLY_BDICS})   # all of them
    elseif(WHATLY_BUNDLE_DICTIONARIES STREQUAL "NONE")
        set(WHATLY_INSTALL_BDICS "")                # none; fetched on first run
    else()
        set(WHATLY_INSTALL_BDICS "")
        foreach(code ${WHATLY_BUNDLE_DICTIONARIES})
            set(_bdic "${WHATLY_DICT_DIR}/${code}.bdic")
            if(_bdic IN_LIST WHATLY_BDICS)
                list(APPEND WHATLY_INSTALL_BDICS "${_bdic}")
            else()
                message(WARNING "WHATLY_BUNDLE_DICTIONARIES: '${code}' is not among "
                                "the built dictionaries and will not be installed")
            endif()
        endforeach()
    endif()
    # An empty set means nothing to install (NONE, or a list that matched none):
    # skip the install() rather than call it with no files, which errors.
    if(WHATLY_INSTALL_BDICS)
        install(FILES ${WHATLY_INSTALL_BDICS}
            DESTINATION ${DATADIR}/whatly/qtwebengine_dictionaries
        )
    endif()
endif()

else()
    set(WHATLY_DICT_COUNT 0)
    target_compile_definitions(whatly PRIVATE WHATLY_NO_SPELLCHECK)
endif()

# Summary message
message(STATUS "")
message(STATUS "========== Whatly Build Configuration ==========")
message(STATUS "Version:                  ${PROJECT_VERSION}")
message(STATUS "Install prefix:           ${CMAKE_INSTALL_PREFIX}")
message(STATUS "Build type:               ${CMAKE_BUILD_TYPE}")
message(STATUS "Git Hash:                 ${GIT_HASH}")
message(STATUS "Git Branch:               ${GIT_BRANCH}")
message(STATUS "Build Timestamp:          ${BUILD_TIMESTAMP}")
message(STATUS "Flatpak Build:            ${FLATPAK_BUILD}")
message(STATUS "================================================")
message(STATUS "")


# ── Coverage ─────────────────────────────────────────────────────────────────
# Instrument the whole app for gcov when -DWHATLY_COVERAGE=ON, so an integration
# run of the real binary (tools/integration.sh) is measurable alongside the unit
# tests. The tests/ subdir applies the same flags to the test targets.
option(WHATLY_COVERAGE "Instrument for gcov/gcovr coverage" OFF)
if(WHATLY_COVERAGE)
    target_compile_options(whatly PRIVATE --coverage -O0 -g)
    target_link_options(whatly PRIVATE --coverage)
endif()

# ── Unit tests ────────────────────────────────────────────────────────────────
# Off by default; enable with -DWHATLY_TESTS=ON. See tests/.
option(WHATLY_TESTS "Build the unit tests (QtTest)" OFF)
if(WHATLY_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
