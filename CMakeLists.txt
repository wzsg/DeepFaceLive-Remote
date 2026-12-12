cmake_minimum_required(VERSION 3.21)

set(DFL_EFFECTIVE_VERSION "0.1.0")
if(DEFINED DFL_VERSION_OVERRIDE AND NOT "${DFL_VERSION_OVERRIDE}" STREQUAL "")
    string(REGEX REPLACE "^v" "" _clean_ver "${DFL_VERSION_OVERRIDE}")
    string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" _numeric_ver "${_clean_ver}")
    if(_numeric_ver)
        set(DFL_EFFECTIVE_VERSION "${_numeric_ver}")
    endif()
endif()

project(DeepFaceLiveRemote
    VERSION ${DFL_EFFECTIVE_VERSION}
    DESCRIPTION "Cross-platform C++ and Qt 6 Quick remote H.264 streaming client"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(DFL_DEPLOY_ON_BUILD "Run windeployqt after building on Windows" ON)

find_package(Threads REQUIRED)

# Xcode 26+ removed legacy Carbon AGL.framework; pre-define WrapOpenGL::WrapOpenGL on macOS
# so Qt 6.8's FindWrapOpenGL.cmake short-circuits without injecting `-framework AGL`.
if(APPLE AND NOT TARGET WrapOpenGL::WrapOpenGL)
    add_library(WrapOpenGL::WrapOpenGL INTERFACE IMPORTED)
    set_target_properties(WrapOpenGL::WrapOpenGL PROPERTIES
        INTERFACE_LINK_LIBRARIES "-framework OpenGL"
    )
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS
    Core
    Gui
    Network
    Multimedia
    Quick
    QuickControls2
    LinguistTools
)

if(APPLE)
    foreach(_qt_tgt IN ITEMS WrapOpenGL::WrapOpenGL Qt6::Gui Qt6::OpenGL Qt6::Quick Qt6::Multimedia)
        if(TARGET ${_qt_tgt})
            get_target_property(_qt_libs ${_qt_tgt} INTERFACE_LINK_LIBRARIES)
            if(_qt_libs)
                string(REGEX REPLACE "(^|;)-framework;AGL(;|$)" ";" _qt_libs "${_qt_libs}")
                string(REGEX REPLACE "-framework AGL" "" _qt_libs "${_qt_libs}")
                string(REGEX REPLACE "[^;]*AGL\\.framework[^;]*" "" _qt_libs "${_qt_libs}")
                list(REMOVE_DUPLICATES _qt_libs)
                set_target_properties(${_qt_tgt} PROPERTIES INTERFACE_LINK_LIBRARIES "${_qt_libs}")
            endif()
        endif()
    endforeach()
endif()

find_package(nlohmann_json CONFIG REQUIRED)
find_path(MDNS_INCLUDE_DIRS "mdns.h" REQUIRED)
find_path(OPENH264_INCLUDE_DIRS "wels/codec_api.h" REQUIRED)
find_library(OPENH264_LIBRARY_RELEASE NAMES openh264 PATH_SUFFIXES lib REQUIRED)
find_library(OPENH264_LIBRARY_DEBUG NAMES openh264 PATH_SUFFIXES debug/lib lib)

add_library(openh264_imported UNKNOWN IMPORTED)
set_target_properties(openh264_imported PROPERTIES
    IMPORTED_LOCATION "${OPENH264_LIBRARY_RELEASE}"
    IMPORTED_LOCATION_RELEASE "${OPENH264_LIBRARY_RELEASE}"
    IMPORTED_LOCATION_RELWITHDEBINFO "${OPENH264_LIBRARY_RELEASE}"
    IMPORTED_LOCATION_MINSIZEREL "${OPENH264_LIBRARY_RELEASE}"
    INTERFACE_INCLUDE_DIRECTORIES "${OPENH264_INCLUDE_DIRS}"
)
if(OPENH264_LIBRARY_DEBUG)
    set_target_properties(openh264_imported PROPERTIES
        IMPORTED_LOCATION_DEBUG "${OPENH264_LIBRARY_DEBUG}"
    )
endif()

qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(DeepFaceLiveRemote
    src/main.cpp
    src/AutoUpdater.h
    src/AutoUpdater.cpp
    src/Protocol.h
    src/Protocol.cpp
    src/H264Codec.h
    src/H264Codec.cpp
    src/MdnsDiscovery.h
    src/MdnsDiscovery.cpp
    src/VideoCaptureSource.h
    src/VideoCaptureSource.cpp
    src/RemoteStreamClient.h
    src/RemoteStreamClient.cpp
)

set_source_files_properties(qml/Main.qml PROPERTIES
    QT_RESOURCE_ALIAS Main.qml
)

qt_add_qml_module(DeepFaceLiveRemote
    URI DeepFaceLive.Remote
    VERSION 1.0
    QML_FILES
        qml/Main.qml
    SOURCES
        src/AppController.h
        src/AppController.cpp
)

set(DFL_TS_FILES
    translations/DeepFaceLiveRemote_en_US.ts
    translations/DeepFaceLiveRemote_zh_CN.ts
    translations/DeepFaceLiveRemote_ko_KR.ts
)
qt_add_translation(DFL_QM_FILES ${DFL_TS_FILES})
qt_add_resources(DeepFaceLiveRemote "app_i18n"
    PREFIX "/i18n"
    BASE "${CMAKE_CURRENT_BINARY_DIR}"
    FILES ${DFL_QM_FILES}
)

target_include_directories(DeepFaceLiveRemote PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_include_directories(DeepFaceLiveRemote SYSTEM PRIVATE
    "${MDNS_INCLUDE_DIRS}"
    "${OPENH264_INCLUDE_DIRS}"
)

target_compile_definitions(DeepFaceLiveRemote PRIVATE
    APP_VERSION="${PROJECT_VERSION}"
    NOMINMAX
)

target_compile_options(DeepFaceLiveRemote PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /utf-8>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>
)

target_link_libraries(DeepFaceLiveRemote PRIVATE
    Threads::Threads
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::Multimedia
    Qt6::Quick
    Qt6::QuickControls2
    nlohmann_json::nlohmann_json
    openh264_imported
    $<$<PLATFORM_ID:Windows>:ws2_32 iphlpapi>
    $<$<PLATFORM_ID:Linux>:dl m>
)

set_target_properties(DeepFaceLiveRemote PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.deepfacelive.remote"
    MACOSX_BUNDLE_BUNDLE_NAME "DeepFaceLive Remote"
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    WIN32_EXECUTABLE TRUE
)

# Optional post-build runtime deployment on Windows so the executable runs directly from the build folder.
if(WIN32 AND DFL_DEPLOY_ON_BUILD)
    get_target_property(_qmake_executable Qt6::qmake IMPORTED_LOCATION)
    if(_qmake_executable)
        get_filename_component(_qt_bin_dir "${_qmake_executable}" DIRECTORY)
        find_program(WINDEPLOYQT_EXECUTABLE windeployqt HINTS "${_qt_bin_dir}")
        if(WINDEPLOYQT_EXECUTABLE)
            add_custom_command(TARGET DeepFaceLiveRemote POST_BUILD
                COMMAND "${WINDEPLOYQT_EXECUTABLE}"
                    --qmldir "${CMAKE_CURRENT_SOURCE_DIR}/qml"
                    --no-translations
                    --no-compiler-runtime
                    "$<TARGET_FILE:DeepFaceLiveRemote>"
                COMMENT "Deploying Qt Quick & Multimedia runtime for DeepFaceLiveRemote..."
            )
        endif()
    endif()
endif()

include(GNUInstallDirs)

install(TARGETS DeepFaceLiveRemote
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
)

# Bundle OpenH264 runtime DLL on Windows during `cmake --install` / CPack
if(WIN32)
    get_filename_component(_openh264_lib_dir "${OPENH264_LIBRARY_RELEASE}" DIRECTORY)
    get_filename_component(_openh264_prefix "${_openh264_lib_dir}" DIRECTORY)
    file(GLOB _openh264_dlls "${_openh264_prefix}/bin/openh264*.dll")
    if(_openh264_dlls)
        install(FILES ${_openh264_dlls} DESTINATION "${CMAKE_INSTALL_BINDIR}")
    endif()
endif()

if(UNIX AND NOT APPLE)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/packaging/deepfacelive-remote.desktop"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/packaging/deepfacelive-remote.svg"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
endif()

qt_generate_deploy_qml_app_script(
    TARGET DeepFaceLiveRemote
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR
)
install(SCRIPT "${deploy_script}")

# ===================== CPack Installer Configuration =====================
set(CPACK_PACKAGE_NAME "DeepFaceLiveRemote")
set(CPACK_PACKAGE_VENDOR "DeepFaceLive")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "DeepFaceLive Remote - LAN H.264 Streamer")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "DeepFaceLiveRemote")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_EXECUTABLES "DeepFaceLiveRemote" "DeepFaceLive Remote")
set(CPACK_CREATE_DESKTOP_LINKS "DeepFaceLiveRemote")

# NSIS Windows Setup Wizard options
set(CPACK_NSIS_DISPLAY_NAME "DeepFaceLive Remote")
set(CPACK_NSIS_PACKAGE_NAME "DeepFaceLive Remote")
set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
set(CPACK_NSIS_CREATE_ICONS_EXTRA
    "CreateShortCut '$DESKTOP\\\\DeepFaceLive Remote.lnk' '$INSTDIR\\\\bin\\\\DeepFaceLiveRemote.exe'"
)
set(CPACK_NSIS_DELETE_ICONS_EXTRA
    "Delete '$DESKTOP\\\\DeepFaceLive Remote.lnk'"
)

include(CPack)
