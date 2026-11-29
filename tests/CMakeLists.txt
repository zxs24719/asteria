find_package(Qt6 6.8 REQUIRED COMPONENTS Test)

qt_add_executable(tst_messagemodel
    tst_messagemodel.cpp
    ../src/MessageModel.cpp
    ../src/MessageModel.h
)

target_include_directories(tst_messagemodel PRIVATE ../src)
target_link_libraries(tst_messagemodel PRIVATE Qt6::Core Qt6::Test)

add_test(NAME message-model COMMAND tst_messagemodel)
