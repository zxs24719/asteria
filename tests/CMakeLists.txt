find_package(Qt6 6.8 REQUIRED COMPONENTS Sql Test Xml)

qt_add_executable(tst_messagemodel
    tst_messagemodel.cpp
    ../src/MessageModel.cpp
    ../src/MessageModel.h
)

target_include_directories(tst_messagemodel PRIVATE ../src)
target_link_libraries(tst_messagemodel PRIVATE Qt6::Core Qt6::Test)

add_test(NAME message-model COMMAND tst_messagemodel)


qt_add_executable(tst_chathistorystore
    tst_chathistorystore.cpp
    ../src/ChatHistoryStore.cpp
    ../src/ChatHistoryStore.h
    ../src/MessageModel.cpp
    ../src/MessageModel.h
)

target_include_directories(tst_chathistorystore PRIVATE ../src)
target_link_libraries(tst_chathistorystore PRIVATE Qt6::Core Qt6::Sql Qt6::Test)

add_test(NAME chat-history-store COMMAND tst_chathistorystore)

if(QXMPP_FOUND)
    qt_add_executable(tst_qxmppmessagecorrection
        tst_qxmppmessagecorrection.cpp
    )
    target_link_libraries(tst_qxmppmessagecorrection PRIVATE
        Qt6::Core Qt6::Xml Qt6::Test PkgConfig::QXMPP
    )
    add_test(NAME qxmpp-message-correction COMMAND tst_qxmppmessagecorrection)
endif()



qt_add_executable(tst_presencesnapshot
    tst_presencesnapshot.cpp
    ../src/PresenceSnapshot.cpp
    ../src/PresenceSnapshot.h
)

target_include_directories(tst_presencesnapshot PRIVATE ../src)
target_link_libraries(tst_presencesnapshot PRIVATE Qt6::Core Qt6::Test)

add_test(NAME presence-snapshot COMMAND tst_presencesnapshot)

 
qt_add_executable(tst_archivedaterange
    tst_archivedaterange.cpp
    ../src/ArchiveDateRange.cpp
    ../src/ArchiveDateRange.h
)

target_include_directories(tst_archivedaterange PRIVATE ../src)
target_link_libraries(tst_archivedaterange PRIVATE Qt6::Core Qt6::Test)

add_test(NAME archive-date-range COMMAND tst_archivedaterange)

qt_add_executable(tst_archiveautofetchpolicy
    tst_archiveautofetchpolicy.cpp
    ../src/ArchiveAutoFetchPolicy.h
)
target_include_directories(tst_archiveautofetchpolicy PRIVATE ../src)
target_link_libraries(tst_archiveautofetchpolicy PRIVATE Qt6::Core Qt6::Test)
add_test(NAME archive-auto-fetch-policy COMMAND tst_archiveautofetchpolicy)

 
qt_add_executable(tst_secretstore
    tst_secretstore.cpp
    ../src/SecretStore.cpp
    ../src/SecretStore.h
)

target_include_directories(tst_secretstore PRIVATE ../src)
target_link_libraries(tst_secretstore PRIVATE Qt6::Core Qt6::Test PkgConfig::SODIUM)

add_test(NAME secret-store COMMAND tst_secretstore)

qt_add_executable(tst_omemomasterkeystore
    tst_omemomasterkeystore.cpp
    ../src/OmemoMasterKeyStore.cpp
    ../src/OmemoMasterKeyStore.h
    ../src/SecretStore.cpp
    ../src/SecretStore.h
)
target_include_directories(tst_omemomasterkeystore PRIVATE ../src)
target_link_libraries(tst_omemomasterkeystore PRIVATE Qt6::Core Qt6::Test PkgConfig::SODIUM)
add_test(NAME omemo-master-key-store COMMAND tst_omemomasterkeystore)


qt_add_executable(tst_secretstoremigration
    tst_secretstoremigration.cpp
    ../src/SecretStoreMigration.cpp
    ../src/SecretStoreMigration.h
    ../src/SecretStore.h
)
target_include_directories(tst_secretstoremigration PRIVATE ../src)
target_link_libraries(tst_secretstoremigration PRIVATE Qt6::Core Qt6::Test PkgConfig::SODIUM)
add_test(NAME secret-store-migration COMMAND tst_secretstoremigration)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    qt_add_executable(tst_secretserviceproviderloss
        tst_secretserviceproviderloss.cpp
        ../src/SecretServiceStore.cpp
        ../src/SecretStore.h
    )
    target_include_directories(tst_secretserviceproviderloss PRIVATE ../src)
    target_link_libraries(tst_secretserviceproviderloss PRIVATE
        Qt6::Core
        Qt6::Test
        PkgConfig::LIBSECRET
        PkgConfig::SODIUM
    )
    add_test(NAME secret-service-provider-loss COMMAND tst_secretserviceproviderloss)

    qt_add_executable(tst_secretservicedbus
        tst_secretservicedbus.cpp
        ../src/SecretServiceStore.cpp
        ../src/SecretStore.h
    )
    target_include_directories(tst_secretservicedbus PRIVATE ../src)
    target_link_libraries(tst_secretservicedbus PRIVATE
        Qt6::Core
        Qt6::Test
        PkgConfig::LIBSECRET
        PkgConfig::SODIUM
    )
    # Run each D-Bus protocol scenario in a fresh process. GIO caches the
    # session-bus connection and libsecret caches SecretService sessions and
    # SecretItem proxies process-wide; resetting only the mock service between
    # Qt test slots does not reset those client-side caches.
    set(SECRET_SERVICE_DBUS_CASES
        cancelledUnlockPromptKeepsLookupAndRemovalFailClosed
        lockTransitionDuringRemovalStopsBeforeDeletingTheNewlyLockedItem
        unlockedSecretRetrievalReturnsDecodedSecret
        lockTransitionDuringSecretRetrievalClearsOutput
        serviceOwnerLossDuringCollectionResolutionIsAProviderError
        listsSecretServiceCollectionsWithLabelsAndLockState
        selectedCollectionRetrievesOnlyItsOwnSecret
        selectedCollectionRemovesOnlyItsOwnSecret
        unavailableSelectedCollectionDoesNotFallBackToDefault
        selectedLockedCollectionPromptDismissalFailsClosed
        selectedLockedCollectionAcceptanceReloadsItems
        selectedCollectionWritesToItsOwnObjectPath
    )
    foreach(test_case IN LISTS SECRET_SERVICE_DBUS_CASES)
        add_test(NAME secret-service-dbus-${test_case}
                 COMMAND tst_secretservicedbus ${test_case})
        if(test_case STREQUAL "selectedCollectionWritesToItsOwnObjectPath")
            # libsecret's synchronous store path includes additional proxy
            # property traffic and can take close to the D-Bus default timeout.
            # Keep this integration test bounded without making all D-Bus cases slow.
            set_tests_properties(secret-service-dbus-${test_case}
                                 PROPERTIES TIMEOUT 60)
        else()
            set_tests_properties(secret-service-dbus-${test_case}
                                 PROPERTIES TIMEOUT 30)
        endif()
    endforeach()
endif()


qt_add_executable(tst_connectionpreferences
    tst_connectionpreferences.cpp
    ../src/ConnectionPreferences.h
)
target_include_directories(tst_connectionpreferences PRIVATE ../src)
target_link_libraries(tst_connectionpreferences PRIVATE Qt6::Core Qt6::Test)

add_test(NAME connection-preferences COMMAND tst_connectionpreferences)


qt_add_executable(tst_messagesendfailure
    tst_messagesendfailure.cpp
    ../src/MessageSendFailure.h
)
target_include_directories(tst_messagesendfailure PRIVATE ../src)
target_link_libraries(tst_messagesendfailure PRIVATE Qt6::Core Qt6::Test)
add_test(NAME message-send-failure COMMAND tst_messagesendfailure)


qt_add_executable(tst_messageretrypolicy
    tst_messageretrypolicy.cpp
    ../src/MessageRetryPolicy.h
)
target_include_directories(tst_messageretrypolicy PRIVATE ../src)
target_link_libraries(tst_messageretrypolicy PRIVATE Qt6::Core Qt6::Test)
add_test(NAME message-retry-policy COMMAND tst_messageretrypolicy)


qt_add_executable(tst_historybackuppolicy
    tst_historybackuppolicy.cpp
    ../src/HistoryBackupPolicy.h
)
target_include_directories(tst_historybackuppolicy PRIVATE ../src)
target_link_libraries(tst_historybackuppolicy PRIVATE Qt6::Core Qt6::Test)
add_test(NAME history-backup-policy COMMAND tst_historybackuppolicy)


qt_add_executable(tst_credentialvaultfilelock
    tst_credentialvaultfilelock.cpp
    ../src/CredentialVaultFileLock.h
)
target_include_directories(tst_credentialvaultfilelock PRIVATE ../src)
target_link_libraries(tst_credentialvaultfilelock PRIVATE Qt6::Core Qt6::Test)
add_test(NAME credential-vault-file-lock COMMAND tst_credentialvaultfilelock)

qt_add_executable(tst_credentialrequestepoch
    tst_credentialrequestepoch.cpp
    ../src/CredentialRequestEpoch.h
)
target_include_directories(tst_credentialrequestepoch PRIVATE ../src)
target_link_libraries(tst_credentialrequestepoch PRIVATE Qt6::Core Qt6::Test)
add_test(NAME credential-request-epoch COMMAND tst_credentialrequestepoch)

qt_add_executable(tst_chatstatepolicy
    tst_chatstatepolicy.cpp
    ../src/ChatStatePolicy.h
)
target_include_directories(tst_chatstatepolicy PRIVATE ../src)
target_link_libraries(tst_chatstatepolicy PRIVATE Qt6::Core Qt6::Test)
add_test(NAME chat-state-policy COMMAND tst_chatstatepolicy)

qt_add_executable(tst_credentialproviderpolicy
    tst_credentialproviderpolicy.cpp
    ../src/CredentialProviderPolicy.h
)
target_include_directories(tst_credentialproviderpolicy PRIVATE ../src)
target_link_libraries(tst_credentialproviderpolicy PRIVATE Qt6::Core Qt6::Test)
add_test(NAME credential-provider-policy COMMAND tst_credentialproviderpolicy)

if(ASTERIA_WITH_QXMPP_OMEMO)
    qt_add_executable(tst_omemoreceivestatus
        tst_omemoreceivestatus.cpp
        ../src/OmemoReceiveStatus.h
    )
    target_include_directories(tst_omemoreceivestatus PRIVATE ../src)
    target_link_libraries(tst_omemoreceivestatus PRIVATE Qt6::Core Qt6::Test QXmpp::Omemo)
    add_test(NAME omemo-receive-status COMMAND tst_omemoreceivestatus)

    qt_add_executable(tst_omemodevicereadiness
        tst_omemodevicereadiness.cpp
        ../src/OmemoDeviceReadiness.h
    )
    target_include_directories(tst_omemodevicereadiness PRIVATE ../src)
    target_link_libraries(tst_omemodevicereadiness PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME omemo-device-readiness COMMAND tst_omemodevicereadiness)

    qt_add_executable(tst_omemoidentitykey
        tst_omemoidentitykey.cpp
        ../src/OmemoIdentityKey.h
    )
    target_include_directories(tst_omemoidentitykey PRIVATE ../src)
    target_link_libraries(tst_omemoidentitykey PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME omemo-identity-key COMMAND tst_omemoidentitykey)

    qt_add_executable(tst_omemodatafile
        tst_omemodatafile.cpp
        ../src/OmemoDataFile.cpp
        ../src/OmemoDataFile.h
    )
    target_include_directories(tst_omemodatafile PRIVATE ../src)
    target_link_libraries(tst_omemodatafile PRIVATE
        Qt6::Core Qt6::Test PkgConfig::SODIUM QXmpp::Omemo
    )
    add_test(NAME omemo-data-file COMMAND tst_omemodatafile)

    qt_add_executable(tst_encryptedomemostorage
        tst_encryptedomemostorage.cpp
        ../src/EncryptedOmemoStorage.cpp
        ../src/EncryptedOmemoStorage.h
        ../src/OmemoDataFile.cpp
        ../src/OmemoDataFile.h
    )
    target_include_directories(tst_encryptedomemostorage PRIVATE ../src)
    target_link_libraries(tst_encryptedomemostorage PRIVATE
        Qt6::Core Qt6::Test PkgConfig::SODIUM QXmpp::Omemo
    )
    add_test(NAME encrypted-omemo-storage COMMAND tst_encryptedomemostorage)

    qt_add_executable(tst_encryptedomemotruststorage
        tst_encryptedomemotruststorage.cpp
        ../src/EncryptedOmemoTrustStorage.cpp
        ../src/EncryptedOmemoTrustStorage.h
    )
    target_include_directories(tst_encryptedomemotruststorage PRIVATE ../src)
    target_link_libraries(tst_encryptedomemotruststorage PRIVATE
        Qt6::Core Qt6::Test PkgConfig::SODIUM QXmpp::Omemo
    )
    add_test(NAME encrypted-omemo-trust-storage COMMAND tst_encryptedomemotruststorage)
endif()


# Main.qml is a single QML component. Keep its object IDs unique so a typo
# cannot prevent QQmlApplicationEngine from loading the application at startup.
add_test(
    NAME qml-main-id-uniqueness
    COMMAND "${CMAKE_COMMAND}"
            "-DQML_FILE=${PROJECT_SOURCE_DIR}/qml/Main.qml"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/check_qml_ids.cmake"
)
