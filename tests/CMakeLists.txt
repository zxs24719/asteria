find_package(Qt6 6.8 REQUIRED COMPONENTS Sql Test)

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
