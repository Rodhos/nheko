add_executable(tst_blurhashurl
    tst_blurhashurl.cpp
    ${CMAKE_SOURCE_DIR}/third_party/blurhash/blurhash.cpp
)

set_target_properties(tst_blurhashurl PROPERTIES AUTOMOC ON)

target_include_directories(tst_blurhashurl PRIVATE ${CMAKE_SOURCE_DIR}/third_party/blurhash)

target_compile_definitions(tst_blurhashurl PRIVATE
    NHEKO_QML_DIR="${CMAKE_SOURCE_DIR}/resources/qml")

target_link_libraries(tst_blurhashurl PRIVATE Qt6::Quick Qt6::Qml Qt6::Test)

add_test(NAME tst_blurhashurl COMMAND tst_blurhashurl)
