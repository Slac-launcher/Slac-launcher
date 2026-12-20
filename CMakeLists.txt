cmake_minimum_required(VERSION 3.21)
project(SlacLauncher LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(WIN32)
    enable_language(RC)
endif()

find_package(CURL REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(miniz CONFIG REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
find_package(WebP CONFIG QUIET)

add_library(slac_core STATIC
    src/util.cpp
    src/i18n.cpp
    src/accounts.cpp
    src/launcher.cpp
    src/mods.cpp
    src/modrinth.cpp
    src/versions.cpp
    src/updater.cpp
    src/translations.cpp
    src/modconfig.cpp
    src/zipfile.cpp
    src/modpack.cpp
    src/nbt.cpp
    src/worlds.cpp
    src/discord.cpp
)
target_include_directories(slac_core PUBLIC src)
target_link_libraries(slac_core PUBLIC
    CURL::libcurl
    OpenSSL::Crypto
    nlohmann_json::nlohmann_json
    miniz::miniz
    crypt32
)

add_executable(SlacLauncher WIN32
    src/gui/main.cpp
    src/gui/MainWindow.cpp
    src/gui/MainWindow.h
    src/gui/CreateInstanceDialog.cpp
    src/gui/CreateInstanceDialog.h
    src/gui/AccountsDialog.cpp
    src/gui/AccountsDialog.h
    src/gui/SettingsDialog.cpp
    src/gui/SettingsDialog.h
    src/gui/InstanceDialog.cpp
    src/gui/InstanceDialog.h
    src/gui/ImageUtil.h
    src/gui/QtTranslation.h
    src/gui/GameLog.h
    src/gui/JavaDialog.cpp
    src/gui/ModVersionDialog.cpp
    src/gui/ModVersionDialog.h
    src/gui/ExportDialog.cpp
    src/gui/ExportDialog.h
    src/gui/WorldsPage.cpp
    src/gui/WorldsPage.h
    src/gui/ConfigPage.cpp
    src/gui/ConfigPage.h
    src/gui/ToggleSwitch.h
    src/gui/UpdateDialog.cpp
    src/gui/UpdateDialog.h
    src/gui/JavaDialog.h
    src/gui/ModsDialog.cpp
    src/gui/ModsDialog.h
    src/gui/ProgressDialog.cpp
    src/gui/ProgressDialog.h
    src/gui/Skins.h
    src/gui/Async.h
    src/gui/Common.h
    src/gui/Theme.h
    resources/resources.qrc
)
if(WIN32)
    target_sources(SlacLauncher PRIVATE resources/app.rc)
endif()
target_link_libraries(SlacLauncher PRIVATE slac_core Qt6::Widgets Qt6::Network)
if(WebP_FOUND)
    target_link_libraries(SlacLauncher PRIVATE WebP::webp)
    target_compile_definitions(SlacLauncher PRIVATE SLAC_HAS_WEBP)
else()
    message(WARNING "libwebp не найден: иконки модов в формате WebP показываться не будут")
endif()

if(WIN32)
    get_filename_component(_qt_install_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
    find_program(WINDEPLOYQT_EXECUTABLE
        NAMES windeployqt.exe windeployqt
        HINTS "${_qt_install_prefix}/bin"
        NO_DEFAULT_PATH
    )

    if(WINDEPLOYQT_EXECUTABLE)
        add_custom_command(TARGET SlacLauncher POST_BUILD
            COMMAND "${WINDEPLOYQT_EXECUTABLE}"
                    "$<IF:$<CONFIG:Debug>,--debug,--release>"
                    --compiler-runtime
                    --no-translations
                    "$<TARGET_FILE:SlacLauncher>"
            COMMENT "Deploying Qt runtime dependencies for SlacLauncher"
            VERBATIM
        )
        if(EXISTS "${_qt_install_prefix}/translations/qtbase_ru.qm" AND EXISTS "${_qt_install_prefix}/translations/qtbase_uk.qm")
        add_custom_command(TARGET SlacLauncher POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:SlacLauncher>/translations"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${_qt_install_prefix}/translations/qtbase_ru.qm"
                    "${_qt_install_prefix}/translations/qtbase_uk.qm"
                    "$<TARGET_FILE_DIR:SlacLauncher>/translations"
            VERBATIM
        )
        else()
            message(WARNING "В Qt нет qtbase_ru.qm / qtbase_uk.qm — стандартные кнопки Qt будут на английском")
        endif()
    else()
        message(WARNING "windeployqt was not found in ${_qt_install_prefix}/bin. Qt DLLs must be deployed manually.")
    endif()
endif()

add_executable(slac-cli src/main.cpp)
target_link_libraries(slac-cli PRIVATE slac_core)

if(MSVC)
    target_compile_options(slac_core PRIVATE /utf-8)
    target_compile_options(SlacLauncher PRIVATE /utf-8)
    target_compile_options(slac-cli PRIVATE /utf-8)
endif()