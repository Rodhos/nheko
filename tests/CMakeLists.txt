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

add_executable(tst_mediafilename
    tst_mediafilename.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaFilenameUtils.cpp
)

set_target_properties(tst_mediafilename PROPERTIES AUTOMOC ON)

target_include_directories(tst_mediafilename PRIVATE ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(tst_mediafilename PRIVATE Qt6::Core Qt6::Test)

add_test(NAME tst_mediafilename COMMAND tst_mediafilename)

add_executable(tst_mediafileutils
    tst_mediafileutils.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaFileUtils.cpp
)

set_target_properties(tst_mediafileutils PROPERTIES AUTOMOC ON)

target_include_directories(tst_mediafileutils PRIVATE ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(tst_mediafileutils PRIVATE Qt6::Core Qt6::Test MatrixClient::MatrixClient)

add_test(NAME tst_mediafileutils COMMAND tst_mediafileutils)

add_executable(tst_guithread
    tst_guithread.cpp
    ${CMAKE_SOURCE_DIR}/src/GuiThread.cpp
)

set_target_properties(tst_guithread PROPERTIES AUTOMOC ON)

target_include_directories(tst_guithread PRIVATE ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(tst_guithread PRIVATE Qt6::Core Qt6::Gui Qt6::Test MatrixClient::MatrixClient)

add_test(NAME tst_guithread COMMAND tst_guithread)

add_executable(tst_mediaurlutils
    tst_mediaurlutils.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaUrlUtils.cpp
)

set_target_properties(tst_mediaurlutils PROPERTIES AUTOMOC ON)

target_include_directories(tst_mediaurlutils PRIVATE ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(tst_mediaurlutils PRIVATE Qt6::Core Qt6::Test)

add_test(NAME tst_mediaurlutils COMMAND tst_mediaurlutils)

add_executable(tst_htmlsanitizer
    tst_htmlsanitizer.cpp
    ${CMAKE_SOURCE_DIR}/src/HtmlSanitizer.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaUrlUtils.cpp
)

set_target_properties(tst_htmlsanitizer PROPERTIES AUTOMOC ON)

target_include_directories(tst_htmlsanitizer PRIVATE ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(tst_htmlsanitizer PRIVATE Qt6::Core Qt6::Test)

add_test(NAME tst_htmlsanitizer COMMAND tst_htmlsanitizer)

add_executable(tst_cachekeys
    tst_cachekeys.cpp
    ${CMAKE_SOURCE_DIR}/src/CacheKeys.cpp
    ${CMAKE_SOURCE_DIR}/src/CacheCryptoStructs.cpp
    ${CMAKE_SOURCE_DIR}/src/Logging.cpp
)

set_target_properties(tst_cachekeys PROPERTIES AUTOMOC ON)

target_include_directories(tst_cachekeys PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}
)

target_link_libraries(tst_cachekeys PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Test MatrixClient::MatrixClient)

add_test(NAME tst_cachekeys COMMAND tst_cachekeys)

add_executable(tst_serialworker
    tst_serialworker.cpp
    ${CMAKE_SOURCE_DIR}/src/SerialWorker.cpp
    ${CMAKE_SOURCE_DIR}/src/GuiThread.cpp
    ${CMAKE_SOURCE_DIR}/src/Logging.cpp
)

set_target_properties(tst_serialworker PROPERTIES AUTOMOC ON)

target_include_directories(tst_serialworker PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}
)

target_link_libraries(tst_serialworker PRIVATE Qt6::Core Qt6::Gui Qt6::Test MatrixClient::MatrixClient)

add_test(NAME tst_serialworker COMMAND tst_serialworker)

add_executable(tst_mediaactions
    tst_mediaactions.cpp
    TestMatrixClient.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaActions.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaFileUtils.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaFilenameUtils.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaUrlUtils.cpp
    ${CMAKE_SOURCE_DIR}/src/EventAccessors.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaImageUtils.cpp
    ${CMAKE_SOURCE_DIR}/src/Logging.cpp
    ${CMAKE_SOURCE_DIR}/src/GuiThread.cpp
)

set_target_properties(tst_mediaactions PROPERTIES AUTOMOC ON)

target_include_directories(tst_mediaactions PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}
)

target_link_libraries(tst_mediaactions PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::Test
    MatrixClient::MatrixClient
)

add_test(NAME tst_mediaactions COMMAND tst_mediaactions)

add_executable(tst_mxcimageprovider
    tst_mxcimageprovider.cpp
    TestMatrixClient.cpp
    ${CMAKE_SOURCE_DIR}/src/MxcImageProvider.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaFileUtils.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaUrlUtils.cpp
    ${CMAKE_SOURCE_DIR}/src/MediaImageUtils.cpp
    ${CMAKE_SOURCE_DIR}/src/Logging.cpp
)

set_target_properties(tst_mxcimageprovider PROPERTIES AUTOMOC ON)

target_include_directories(tst_mxcimageprovider PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}
)

target_link_libraries(tst_mxcimageprovider PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::Quick
    Qt6::Qml
    Qt6::Test
    MatrixClient::MatrixClient
)

add_test(NAME tst_mxcimageprovider COMMAND tst_mxcimageprovider)
