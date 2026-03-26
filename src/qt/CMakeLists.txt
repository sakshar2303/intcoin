# INTcoin Qt GUI Library (Layer 10)

find_package(Qt6 COMPONENTS Core Gui Widgets Network QUIET)
find_package(Qt6 COMPONENTS DBus QUIET)

if(NOT Qt6_FOUND)
    message(STATUS "Qt6 not found - skipping GUI build")
    return()
endif()

# Check if Qt is static (for plugin imports)
get_target_property(qt_lib_type Qt6::Core TYPE)

# Function to import platform plugins for static Qt builds
function(import_plugins target)
    if(qt_lib_type STREQUAL "STATIC_LIBRARY")
        set(plugins Qt6::QMinimalIntegrationPlugin)
        if(CMAKE_SYSTEM_NAME MATCHES "^(Linux|FreeBSD)$")
            list(APPEND plugins Qt6::QXcbIntegrationPlugin)
        elseif(WIN32)
            list(APPEND plugins Qt6::QWindowsIntegrationPlugin Qt6::QModernWindowsStylePlugin)
        elseif(APPLE)
            list(APPEND plugins Qt6::QCocoaIntegrationPlugin Qt6::QMacStylePlugin)
        endif()
        qt6_import_plugins(${target}
            INCLUDE ${plugins}
            EXCLUDE_BY_TYPE
                accessiblebridge
                platforms
                platforms_darwin
                xcbglintegrations
                platformthemes
                platforminputcontexts
                generic
                iconengines
                imageformats
                egldeviceintegrations
                styles
                networkaccess
                networkinformation
                tls
        )
    endif()
endfunction()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Disable zstd compression for Qt resources (Qt from aqtinstall may not have zstd support)
# Use zlib compression instead which is always available
if(WIN32)
    set(CMAKE_AUTORCC_OPTIONS "--compress-algo" "zlib" "--compress" "9")
endif()

# GUI utility sources (always built for testing)
set(GUI_UTIL_SOURCES
    guiconstants.h
    guiutil.h
    guiutil.cpp
    unitdisplaytype.h
    intcoinamount.h
    intcoinamount.cpp
    platformstyle.h
    platformstyle.cpp
    networkstyle.h
    networkstyle.cpp
    intcoinaddressvalidator.h
    intcoinaddressvalidator.cpp
    qvalidatedlineedit.h
    qvalidatedlineedit.cpp
    notificator.h
    notificator.cpp
    paymentserver.h
    paymentserver.cpp
    csvmodelwriter.h
    csvmodelwriter.cpp
)

# Model sources
set(MODEL_SOURCES
    addresstablemodel.h
    addresstablemodel.cpp
    transactionrecord.h
    transactionrecord.cpp
    transactiondesc.h
    transactiondesc.cpp
    transactiontablemodel.h
    transactiontablemodel.cpp
    walletmodel.h
    walletmodel.cpp
    walletcontroller.h
    walletcontroller.cpp
    clientmodel.h
    clientmodel.cpp
    optionsmodel.h
    optionsmodel.cpp
    peertablemodel.h
    peertablemodel.cpp
    peertablesortproxy.h
    peertablesortproxy.cpp
    bantablemodel.h
    bantablemodel.cpp
    recentrequeststablemodel.h
    recentrequeststablemodel.cpp
)

# Page/widget sources
set(PAGE_SOURCES
    overviewpage.h
    overviewpage.cpp
    sendcoinsentry.h
    sendcoinsentry.cpp
    sendcoinspage.h
    sendcoinspage.cpp
    receivepage.h
    receivepage.cpp
    qrimagewidget.h
    qrimagewidget.cpp
    modaloverlay.h
    modaloverlay.cpp
    splashscreen.h
    splashscreen.cpp
    trafficgraphwidget.h
    trafficgraphwidget.cpp
    transactionfilterproxy.h
    transactionfilterproxy.cpp
    transactionview.h
    transactionview.cpp
    walletframe.h
    walletframe.cpp
    walletview.h
    walletview.cpp
)

# Dialog sources
set(DIALOG_SOURCES
    aboutdialog.h
    aboutdialog.cpp
    askpassphrasedialog.h
    askpassphrasedialog.cpp
    createwalletdialog.h
    createwalletdialog.cpp
    intro.h
    intro.cpp
    openuridialog.h
    openuridialog.cpp
    rpcconsole.h
    rpcconsole.cpp
    settingsdialog.h
    settingsdialog.cpp
    seedphrasedialog.h
    seedphrasedialog.cpp
    signverifymessagedialog.h
    signverifymessagedialog.cpp
    startupdialog.h
    startupdialog.cpp
    addressbookpage.h
    addressbookpage.cpp
    editaddressdialog.h
    editaddressdialog.cpp
    coincontroldialog.h
    coincontroldialog.cpp
    coincontroltreewidget.h
    coincontroltreewidget.cpp
    transactiondescdialog.h
    transactiondescdialog.cpp
    backupwalledialog.h
    backupwalledialog.cpp
    qrcodedialog.h
    qrcodedialog.cpp
    pstoperationsdialog.h
    pstoperationsdialog.cpp
    paymentcodedialog.h
    paymentcodedialog.cpp
)

# Node management sources (RPC-only mode)
set(NODE_SOURCES
    nodeinterface.h
    nodedetector.h
    nodedetector.cpp
    credentialstore.h
    credentialstore.cpp
    rpcclient.h
    rpcclient.cpp
    nodemanager.h
    nodemanager.cpp
)

# Main window sources
set(MAIN_SOURCES
    intcoingui.h
    intcoingui.cpp
)

# Qt resources (icons, themes, branding)
set(QT_RESOURCES
    res/intcoin.qrc
)

# Create the GUI library
add_library(intcoin_qt STATIC
    ${GUI_UTIL_SOURCES}
    ${MODEL_SOURCES}
    ${PAGE_SOURCES}
    ${DIALOG_SOURCES}
    ${NODE_SOURCES}
    ${MAIN_SOURCES}
    ${QT_RESOURCES}
)

target_include_directories(intcoin_qt PUBLIC
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(intcoin_qt PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    intcoin_primitives
    intcoin_util
    intcoin_script
)

# Optional DBus support for Linux notifications
if(Qt6DBus_FOUND)
    target_link_libraries(intcoin_qt PUBLIC Qt6::DBus)
    target_compile_definitions(intcoin_qt PRIVATE USE_DBUS)
endif()

# Optional QR code support (libqrencode)
find_library(QRENCODE_LIBRARY NAMES qrencode)
find_path(QRENCODE_INCLUDE_DIR qrencode.h)

if(QRENCODE_LIBRARY AND QRENCODE_INCLUDE_DIR)
    message(STATUS "Found libqrencode: ${QRENCODE_LIBRARY}")
    target_compile_definitions(intcoin_qt PRIVATE USE_QRCODE)
    target_include_directories(intcoin_qt PRIVATE ${QRENCODE_INCLUDE_DIR})
    target_link_libraries(intcoin_qt PRIVATE ${QRENCODE_LIBRARY})
else()
    message(STATUS "libqrencode not found - QR code support disabled")
endif()

# Exclude unwanted plugins from intcoin_qt library for static builds
if(qt_lib_type STREQUAL "STATIC_LIBRARY")
    qt6_import_plugins(intcoin_qt
        EXCLUDE_BY_TYPE
            accessiblebridge
            platforms
            platforms_darwin
            xcbglintegrations
            platformthemes
            platforminputcontexts
            generic
            iconengines
            imageformats
            egldeviceintegrations
            styles
            networkaccess
            networkinformation
            tls
    )
endif()

# Application executable (optional)
if(BUILD_GUI)
    add_executable(intcoin-qt
        main.cpp
    )

    # Windows resources (icon, version info)
    add_windows_resources(intcoin-qt res/intcoin-qt-res.rc)
    add_windows_application_manifest(intcoin-qt)

    target_link_libraries(intcoin-qt PRIVATE
        intcoin_qt
    )

    # Import Qt platform plugins for static builds
    import_plugins(intcoin-qt)

    # Windows-specific settings
    if(WIN32)
        # Hide console window for GUI app
        set_target_properties(intcoin-qt PROPERTIES WIN32_EXECUTABLE TRUE)

        # Link zstd if available (for Qt resource compression)
        # Qt6 from aqtinstall may add -lzstd as transitive dependency
        # Add lib directories so linker can find it
        if(ZSTD_ROOT)
            target_link_directories(intcoin-qt PRIVATE ${ZSTD_ROOT}/lib)
        endif()
        if(DEPS_PREFIX)
            target_link_directories(intcoin-qt PRIVATE ${DEPS_PREFIX}/zstd/lib)
        endif()
        if(NOT ZSTD_LIBRARY)
            find_library(ZSTD_LIBRARY NAMES zstd libzstd libzstd.a
                HINTS ${ZSTD_ROOT}/lib ${DEPS_PREFIX}/zstd/lib
            )
        endif()
        if(ZSTD_LIBRARY AND EXISTS "${ZSTD_LIBRARY}")
            message(STATUS "Found zstd: ${ZSTD_LIBRARY}")
            target_link_libraries(intcoin-qt PRIVATE ${ZSTD_LIBRARY})
        endif()

        # Windows system libraries needed by Qt and OpenSSL
        # Use linker groups to handle circular dependencies between static libraries
        target_link_options(intcoin-qt PRIVATE
            "LINKER:--start-group"
        )
        target_link_libraries(intcoin-qt PRIVATE
            ws2_32          # Windows sockets (OpenSSL, networking)
            iphlpapi        # IP helper (networking)
            crypt32         # Certificate store (OpenSSL)
            bcrypt          # Cryptography (OpenSSL)
            advapi32        # Registry, security (OpenSSL)
            shlwapi         # Shell functions
            userenv         # User environment
            mpr             # Network resources
            kernel32
            user32
            gdi32
            winspool
            shell32
            ole32
            oleaut32
            uuid
            comdlg32
        )
        target_link_options(intcoin-qt PRIVATE
            "LINKER:--end-group"
        )
    endif()

    # macOS-specific settings
    if(APPLE)
        # Security framework for Keychain access (credential storage)
        target_link_libraries(intcoin-qt PRIVATE "-framework Security")
        set(MACOSX_BUNDLE_ICON_FILE intcoin.icns)
        set(MACOSX_BUNDLE_EXECUTABLE_NAME intcoin-qt)
        set(APP_ICON_MACOS ${CMAKE_CURRENT_SOURCE_DIR}/res/icons/intcoin.icns)
        set_source_files_properties(${APP_ICON_MACOS} PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources")
        target_sources(intcoin-qt PRIVATE ${APP_ICON_MACOS})
        set_target_properties(intcoin-qt PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_BUNDLE_NAME "INTcoin-Qt"
            MACOSX_BUNDLE_BUNDLE_VERSION "1.0.0"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0.0"
            MACOSX_BUNDLE_GUI_IDENTIFIER "org.international-coin.intcoin-qt"
            MACOSX_BUNDLE_ICON_FILE "intcoin.icns"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/res/Info.plist.in"
        )
    endif()

    install(TARGETS intcoin-qt DESTINATION bin)
endif()

# Add tests subdirectory
if(BUILD_TESTS)
    add_subdirectory(test)
endif()
