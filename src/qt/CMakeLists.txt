# INTcoin Qt Wallet

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Qt sources
set(QT_SOURCES
    main.cpp
    mainwindow.cpp
    mainwindow.h
    setupwizard.cpp
    setupwizard.h
    walletwidget.cpp
    walletwidget.h
    debugwindow.cpp
    debugwindow.h
    guiutil.cpp
    guiutil.h
    guiconstants.h
    intcoinamount.cpp
    intcoinamount.h
    platformstyle.cpp
    platformstyle.h
    unitdisplaytype.h
)

# Resources
set(QT_RESOURCES
    res/intcoin.qrc
)

# Create executable
if(APPLE)
    set(MACOSX_BUNDLE_ICON_FILE intcoin.icns)
    set(APP_ICON_MACOS "${CMAKE_CURRENT_SOURCE_DIR}/res/icons/intcoin.icns")
    set_source_files_properties(${APP_ICON_MACOS} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")

    add_executable(intcoin-qt MACOSX_BUNDLE
        ${QT_SOURCES}
        ${QT_RESOURCES}
        ${APP_ICON_MACOS}
    )

    set_target_properties(intcoin-qt PROPERTIES
        BUNDLE True
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.international-coin.intcoin-qt"
        MACOSX_BUNDLE_BUNDLE_NAME "INTcoin"
        MACOSX_BUNDLE_BUNDLE_VERSION "1.0.0"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0.0"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/res/Info.plist.in"
    )
else()
    add_executable(intcoin-qt
        ${QT_SOURCES}
        ${QT_RESOURCES}
    )
endif()

# Link libraries
target_link_libraries(intcoin-qt PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    intcoin_node
    intcoin_rpc
    intcoin_lightning
    intcoin_wallet
    intcoin_sync
    intcoin_explorer
    intcoin_mempool
    intcoin_policy
    intcoin_mining
    intcoin_net
    intcoin_storage
    intcoin_pow
    intcoin_script
    intcoin_crypto
    intcoin_consensus
    intcoin_primitives
    intcoin_util
)

# Include directories
target_include_directories(intcoin-qt PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)

# Install
install(TARGETS intcoin-qt
    BUNDLE DESTINATION .
    RUNTIME DESTINATION bin
)
