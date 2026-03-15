# INTcoin Qt GUI Library (Layer 10)

find_package(Qt6 COMPONENTS Core Gui Widgets QUIET)

if(NOT Qt6_FOUND)
    message(STATUS "Qt6 not found - skipping GUI build")
    return()
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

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
)

# Model sources
set(MODEL_SOURCES
    addresstablemodel.h
    addresstablemodel.cpp
    transactionrecord.h
    transactionrecord.cpp
    transactiontablemodel.h
    transactiontablemodel.cpp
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
    miningpage.h
    miningpage.cpp
)

# Dialog sources
set(DIALOG_SOURCES
    aboutdialog.h
    aboutdialog.cpp
    settingsdialog.h
    settingsdialog.cpp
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
    intcoin_consensus
    intcoin_primitives
    intcoin_util
)

# Application executable (optional)
if(BUILD_GUI)
    add_executable(intcoin-qt
        main.cpp
    )

    target_link_libraries(intcoin-qt PRIVATE
        intcoin_qt
    )

    install(TARGETS intcoin-qt DESTINATION bin)
endif()
