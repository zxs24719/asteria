cmake_minimum_required(VERSION 3.24)

project(AsteriaXMPP VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

if(MSVC)
    add_compile_options(/utf-8)
endif()

option(ASTERIA_REQUIRE_QXMPP "Fail configuration when QXmpp is not found" ON)
option(ASTERIA_REQUIRE_QXMPP_OMEMO "Fail configuration when QXmpp was built without its OMEMO component" OFF)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network Sql Qml Quick QuickControls2 Concurrent LinguistTools)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)
endif()

# QXmpp installs a pkg-config file. Debian's Qt 6 development package uses
# the module name QXmppQt6; other packagers may use a lower-case name.
# QXmpp 1.16+ provides the task-based MUC API and manager interfaces used here.
if(PkgConfig_FOUND)
    pkg_check_modules(QXMPP QUIET IMPORTED_TARGET "QXmppQt6>=1.16")
    if(NOT QXMPP_FOUND)
        pkg_check_modules(QXMPP QUIET IMPORTED_TARGET "qxmpp-qt6>=1.16")
    endif()
    if(NOT QXMPP_FOUND)
        pkg_check_modules(QXMPP QUIET IMPORTED_TARGET "qxmpp>=1.16")
    endif()
endif()
if(NOT QXMPP_FOUND AND ASTERIA_REQUIRE_QXMPP)
    message(FATAL_ERROR
        "QXmpp 1.16+ was not found. Install a Qt 6 build of QXmpp and ensure its "
        ".pc file is visible through PKG_CONFIG_PATH. See docs/BUILDING.md.")
endif()

# QXmpp keeps OMEMO as an optional CMake component. Do not infer availability
# from the core pkg-config module: require the exported target explicitly.
set(ASTERIA_WITH_QXMPP_OMEMO OFF)
if(QXMPP_FOUND)
    # QXmpp 1.17.2 installs its optional module as the separate
    # QXmppOmemoQt6 package (QXmppOmemoQt6Config.cmake).
    find_package(QXmppOmemoQt6 CONFIG QUIET)
    if(TARGET QXmpp::Omemo)
        set(ASTERIA_WITH_QXMPP_OMEMO ON)
    endif()
endif()
if(ASTERIA_REQUIRE_QXMPP_OMEMO AND NOT ASTERIA_WITH_QXMPP_OMEMO)
    message(FATAL_ERROR
        "QXmpp's OMEMO component was not found. Rebuild QXmpp with "
        "-DBUILD_OMEMO=ON and make QXmppOmemoQt6Config.cmake visible "
        "through CMAKE_PREFIX_PATH. See docs/BUILDING.md.")
endif()

qt_add_executable(AsteriaXMPP
    src/main.cpp
    src/ChatController.cpp
    src/ChatController.h
    src/ChatStatePolicy.h
    src/CredentialRequestEpoch.h
    src/CredentialProviderPolicy.h
    src/ConnectionPreferences.h
    src/HistoryBackupPolicy.h
    src/ChatHistoryStore.cpp
    src/ChatHistoryStore.h
    src/MessageModel.cpp
    src/MessageModel.h
    src/PresenceSnapshot.cpp
    src/PresenceSnapshot.h
    src/ArchiveDateRange.cpp
    src/ArchiveDateRange.h
    src/LanguageCatalog.cpp
    src/LanguageCatalog.h
    src/SecretStore.cpp
    src/SecretStore.h
    src/OmemoMasterKeyStore.cpp
    src/OmemoMasterKeyStore.h
    src/SecretStoreMigration.cpp
    src/SecretStoreMigration.h
    src/CredentialVaultFileLock.h
    src/SecretServiceValue.h
    src/SecretServiceStore.cpp
)

target_compile_definitions(AsteriaXMPP PRIVATE ASTERIA_VERSION="${PROJECT_VERSION}")

if(ASTERIA_WITH_QXMPP_OMEMO)
    target_sources(AsteriaXMPP PRIVATE
        src/OmemoBuildCheck.cpp
        src/OmemoReceiveStatus.h
        src/OmemoIdentityKey.h
        src/OmemoDeviceReadiness.h
        src/OmemoDataFile.cpp
        src/OmemoDataFile.h
        src/EncryptedOmemoStorage.cpp
        src/EncryptedOmemoStorage.h
        src/EncryptedOmemoTrustStorage.cpp
        src/EncryptedOmemoTrustStorage.h)
    target_link_libraries(AsteriaXMPP PRIVATE QXmpp::Omemo)
    target_compile_definitions(AsteriaXMPP PRIVATE ASTERIA_WITH_QXMPP_OMEMO=1)
else()
    target_compile_definitions(AsteriaXMPP PRIVATE ASTERIA_WITH_QXMPP_OMEMO=0)
endif()

qt_add_qml_module(AsteriaXMPP
    URI Asteria
    VERSION 1.0
    QML_FILES
        qml/Main.qml
)

if(QXMPP_FOUND)
    target_link_libraries(AsteriaXMPP PRIVATE PkgConfig::QXMPP)
    target_compile_definitions(AsteriaXMPP PRIVATE ASTERIA_WITH_QXMPP=1)
else()
    target_compile_definitions(AsteriaXMPP PRIVATE ASTERIA_WITH_QXMPP=0)
endif()

target_link_libraries(AsteriaXMPP PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::Sql
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Concurrent
    PkgConfig::SODIUM
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(AsteriaXMPP PRIVATE PkgConfig::LIBSECRET)
endif()

# New locale catalogues added under translations/ are picked up automatically.
file(GLOB ASTERIA_TRANSLATION_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/translations/asteria_*.ts"
)
qt_add_translations(AsteriaXMPP
    TS_FILES ${ASTERIA_TRANSLATION_FILES}
    RESOURCE_PREFIX "/i18n"
)

if(ANDROID)
    set_property(TARGET AsteriaXMPP PROPERTY QT_ANDROID_PACKAGE_SOURCE_DIR
        "${CMAKE_CURRENT_SOURCE_DIR}/android")
endif()

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

install(TARGETS AsteriaXMPP RUNTIME DESTINATION bin)
