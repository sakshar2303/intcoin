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
    optionsmodel.cpp
    optionsmodel.h
    rpcconsole.cpp
    rpcconsole.h
    notificator.cpp
    notificator.h
    qtloghandler.cpp
    qtloghandler.h
    crashhandler.cpp
    crashhandler.h
    nodeinterface.h
    localnodeinterface.cpp
    localnodeinterface.h
    remotenodeinterface.cpp
    remotenodeinterface.h
    rpcclient.cpp
    rpcclient.h
    qrcodedialog.cpp
    qrcodedialog.h
    qrimagewidget.cpp
    qrimagewidget.h

    # Dialogs
    dialogs/encryptwalletdialog.cpp
    dialogs/encryptwalletdialog.h
    dialogs/unlockdialog.cpp
    dialogs/unlockdialog.h
    dialogs/changepassphrasedialog.cpp
    dialogs/changepassphrasedialog.h
    dialogs/confirmsendcoinsdialog.cpp
    dialogs/confirmsendcoinsdialog.h
    dialogs/transactiondetailsdialog.cpp
    dialogs/transactiondetailsdialog.h
    dialogs/settingsdialog.cpp
    dialogs/settingsdialog.h
    dialogs/editaddressdialog.cpp
    dialogs/editaddressdialog.h
    dialogs/coincontroldialog.cpp
    dialogs/coincontroldialog.h
    dialogs/peerdetailsdialog.cpp
    dialogs/peerdetailsdialog.h
    dialogs/banlistdialog.cpp
    dialogs/banlistdialog.h
    dialogs/backupwalletdialog.cpp
    dialogs/backupwalletdialog.h
    dialogs/exportkeysdialog.cpp
    dialogs/exportkeysdialog.h
    dialogs/exporttransactionsdialog.cpp
    dialogs/exporttransactionsdialog.h
    dialogs/signmessagedialog.cpp
    dialogs/signmessagedialog.h
    dialogs/verifymessagedialog.cpp
    dialogs/verifymessagedialog.h
    dialogs/debuginfodialog.cpp
    dialogs/debuginfodialog.h
    dialogs/errorreportdialog.cpp
    dialogs/errorreportdialog.h
    dialogs/rpcconnectiondialog.cpp
    dialogs/rpcconnectiondialog.h
    dialogs/bumpfeedialog.cpp
    dialogs/bumpfeedialog.h
    dialogs/openchanneldialog.cpp
    dialogs/openchanneldialog.h
    dialogs/closechanneldialog.cpp
    dialogs/closechanneldialog.h
    dialogs/createinvoicedialog.cpp
    dialogs/createinvoicedialog.h
    dialogs/payinvoicedialog.cpp
    dialogs/payinvoicedialog.h

    # Settings pages
    settings/generalsettingspage.cpp
    settings/generalsettingspage.h
    settings/networksettingspage.cpp
    settings/networksettingspage.h
    settings/walletsettingspage.cpp
    settings/walletsettingspage.h
    settings/displaysettingspage.cpp
    settings/displaysettingspage.h

    # Widgets
    widgets/encryptionstatusindicator.cpp
    widgets/encryptionstatusindicator.h
    widgets/sendcoinsentry.cpp
    widgets/sendcoinsentry.h
    widgets/feeestimationwidget.cpp
    widgets/feeestimationwidget.h
    widgets/transactionfilterwidget.cpp
    widgets/transactionfilterwidget.h
    widgets/natstatuswidget.cpp
    widgets/natstatuswidget.h

    # Pages
    pages/sendpage.cpp
    pages/sendpage.h
    pages/historypage.cpp
    pages/historypage.h
    pages/addressbookpage.cpp
    pages/addressbookpage.h
    pages/miningpage.cpp
    pages/miningpage.h
    pages/lightningpage.cpp
    pages/lightningpage.h

    # Models
    models/sendcoinsrecipient.h
    models/transactiontablemodel.cpp
    models/transactiontablemodel.h
    models/addresstablemodel.cpp
    models/addresstablemodel.h
    models/coincontrolmodel.cpp
    models/coincontrolmodel.h
    models/peertablemodel.cpp
    models/peertablemodel.h
    models/lightningchannelmodel.cpp
    models/lightningchannelmodel.h
    models/lightningpaymentmodel.cpp
    models/lightningpaymentmodel.h
    models/lightningpeermodel.cpp
    models/lightningpeermodel.h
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

# Static Qt builds need zstd for resource decompression.
# Qt6 rcc generates code calling qResourceFeatureZstd() which must be defined.
if(ZSTD_LIBRARY)
    target_link_libraries(intcoin-qt PRIVATE ${ZSTD_LIBRARY})
    target_compile_definitions(intcoin-qt PRIVATE QT_FEATURE_zstd=1)
endif()

# Provide qResourceFeatureZstd() for static Qt builds
# This function is called by rcc-generated code to check zstd support
if(CMAKE_CROSSCOMPILING OR (WIN32 AND NOT BUILD_SHARED_LIBS))
    target_sources(intcoin-qt PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/qt_zstd_stub.cpp)
endif()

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
