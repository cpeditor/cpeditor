cmake_minimum_required(VERSION 3.5...3.12)

if(APPLE)
  # Qt 6.10 itself needs macOS 13, so target it directly
  set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum OS X deployment version")
endif()

project(cpeditor LANGUAGES CXX VERSION 7.2.0)

set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# Qt 6 requires C++17
set(CMAKE_CXX_STANDARD 17)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(WIN32)
  set(GUI_TYPE WIN32)
endif()

set(QT_DEFAULT_QT_MAJOR_VERSION 6 CACHE STRING "Default Qt major version")
find_package(Qt6 COMPONENTS Widgets REQUIRED)
find_package(Qt6 COMPONENTS Network REQUIRED)
find_package(Qt6 COMPONENTS Core5Compat REQUIRED)
find_package(Qt6 COMPONENTS LinguistTools REQUIRED)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
find_package(KF6SyntaxHighlighting REQUIRED)

set(QAPPLICATION_CLASS QApplication CACHE STRING "Inheritance class for SingleApplication")

add_subdirectory(third_party/singleapplication)

add_subdirectory(third_party/QtFindReplaceDialog/dialogs)

add_subdirectory(third_party/lsp-cpp)

add_subdirectory(third_party/qhttp)

add_subdirectory(third_party/FakeVim)

add_subdirectory(third_party/diff_match_patch)

option(PORTABLE_VERSION "Build the portable version" Off)
option(USE_CLANG_TIDY "Use clang-tidy to lint the files" Off)

string(TIMESTAMP BUILD_DATE "%Y-%m-%d")
message(STATUS "Makefile generated on ${BUILD_DATE}")

if(${PORTABLE_VERSION})
  message(STATUS "Will build the portable version")
else()
  message(STATUS "Will build the setup version")
endif()

# https://medium.com/@alasher/colored-c-compiler-output-with-ninja-clang-gcc-10bfe7f2b949
option(FORCE_COLORED_OUTPUT "Always produce ANSI-colored output (GNU/Clang only)." On)
if(${FORCE_COLORED_OUTPUT})
  if("${CMAKE_CXX_COMPILER_ID}" STREQUAL "GNU")
    add_compile_options(-fdiagnostics-color=always)
  elseif("${CMAKE_CXX_COMPILER_ID}" STREQUAL "Clang")
    add_compile_options(-fcolor-diagnostics)
  endif()
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/.git)
  find_package(Git)
  if(GIT_FOUND)
    execute_process(
      COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
      OUTPUT_VARIABLE "GIT_COMMIT_HASH"
      OUTPUT_STRIP_TRAILING_WHITESPACE)
    message(STATUS "Git commit hash: ${GIT_COMMIT_HASH}")
    execute_process(
      COMMAND ${GIT_EXECUTABLE} describe --long --tags --abbrev=8
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
      OUTPUT_VARIABLE "GIT_DESCRIBE"
      OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT "${GIT_DESCRIBE}" EQUAL "")
      string(REGEX REPLACE "(.+)-(.+)-(.+)" "\\2" "COMMITS_SINCE_LAST_RELEASE" "${GIT_DESCRIBE}")
      if(NOT "${COMMITS_SINCE_LAST_RELEASE}" EQUAL "0")
        string(REGEX REPLACE "(.+)-(.+)-(.+)" "\\1.r\\2.\\3" "DISPLAY_VERSION" "${GIT_DESCRIBE}")
        string(REGEX REPLACE "(.+)-(.+)-.+" "\\1.\\2" "FOUR_PART_VERSION" "${GIT_DESCRIBE}")
      else()
        string(REGEX REPLACE "([0-9]+\\.[0-9]+)\\..+" "v\\1" "MINOR_VERSION" "${GIT_DESCRIBE}")
      endif()
    endif()
  endif()
endif()
if(NOT DEFINED "DISPLAY_VERSION")
  set("DISPLAY_VERSION" "${PROJECT_VERSION}")
  set("FOUR_PART_VERSION" "${PROJECT_VERSION}.0")
endif()
# Tags like "V.12.15" or "v12.15": keep only the numbers, as four parts (Windows needs a numeric version)
string(REGEX REPLACE "^[^0-9]+" "" "FOUR_PART_VERSION" "${FOUR_PART_VERSION}")
if("${FOUR_PART_VERSION}" MATCHES "^[0-9]+\\.[0-9]+$")
  set("FOUR_PART_VERSION" "${FOUR_PART_VERSION}.0.0")
elseif("${FOUR_PART_VERSION}" MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
  set("FOUR_PART_VERSION" "${FOUR_PART_VERSION}.0")
elseif(NOT "${FOUR_PART_VERSION}" MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+\\.[0-9]+$")
  set("FOUR_PART_VERSION" "${PROJECT_VERSION}.0")
endif()
message(STATUS "Display version: ${DISPLAY_VERSION}")
message(STATUS "Four part version: ${FOUR_PART_VERSION}")
message(STATUS "Minor version: ${MINOR_VERSION}")

if (WIN32)
    string(REGEX REPLACE "\\." "," "COMMA_VERSION" "${FOUR_PART_VERSION}")
	configure_file(cmake/version.rc.in ${CMAKE_BINARY_DIR}/generated/version.rc)
endif()

configure_file(cmake/version.hpp.in ${CMAKE_BINARY_DIR}/generated/version.hpp)
configure_file(cmake/portable.hpp.in ${CMAKE_BINARY_DIR}/generated/portable.hpp)
configure_file(cmake/cpeditor.appdata.xml.in ${PROJECT_SOURCE_DIR}/dist/linux/cpeditor.appdata.xml)

add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/generated/SettingsHelper.hpp ${CMAKE_BINARY_DIR}/generated/SettingsInfo.cpp
                   COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/src/Settings/genSettings.py ${PROJECT_SOURCE_DIR}/src/Settings/settings.json
                   WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
                   DEPENDS ${PROJECT_SOURCE_DIR}/src/Settings/settings.json ${PROJECT_SOURCE_DIR}/src/Settings/genSettings.py)

qt_standard_project_setup(I18N_TRANSLATED_LANGUAGES el_GR es_MX pt_BR ru_RU zh_CN zh_TW ar_EG hi_IN)

# Define translation files
set(TS_FILES
    translations/ar_EG.ts
    translations/el_GR.ts
    translations/es_MX.ts
    translations/hi_IN.ts
    translations/pt_BR.ts
    translations/ru_RU.ts
    translations/zh_CN.ts
    translations/zh_TW.ts
)

# Create lupdate target to update .ts files
qt6_add_lupdate(cpeditor
    TS_FILES ${TS_FILES}
    SOURCES src ui
    NO_GLOBAL_TARGET
)

# Create .qm files from .ts files and generate resource
qt6_add_translations(cpeditor
    TS_FILES ${TS_FILES}
    RESOURCE_PREFIX "/translations"
)

set_property(SOURCE ${CMAKE_BINARY_DIR}/generated/SettingsHelper.hpp ${CMAKE_BINARY_DIR}/generated/SettingsInfo.cpp PROPERTY SKIP_AUTOGEN ON)

if(USE_CLANG_TIDY)
	if(WIN32)
		set(CMAKE_CXX_CLANG_TIDY "clang-tidy")
	else()
		set(CMAKE_CXX_CLANG_TIDY "${PROJECT_SOURCE_DIR}/tools/clang-tidy-wrapper.sh")
	endif()
	message(STATUS "clang-tidy checks will be performed")
endif()

set(RESOURCES resources/resources.qrc)
if(APPLE)
  list(APPEND RESOURCES resources/macos-resources.qrc)
endif()
if(WIN32)
  list(APPEND RESOURCES ${CMAKE_BINARY_DIR}/generated/version.rc)
endif()

add_executable(cpeditor
    ${GUI_TYPE}

    src/Core/Checker.cpp
    src/Core/Checker.hpp
    src/Core/Compiler.cpp
    src/Core/Compiler.hpp
    src/Core/EventLogger.cpp
    src/Core/EventLogger.hpp
    src/Core/MessageLogger.cpp
    src/Core/MessageLogger.hpp
    src/Core/Runner.cpp
    src/Core/Runner.hpp
    src/Core/SessionManager.cpp
    src/Core/SessionManager.hpp
    src/Core/StyleManager.cpp
    src/Core/StyleManager.hpp
    src/Core/TestCasesCopyPaster.cpp
    src/Core/TestCasesCopyPaster.hpp
    src/Core/Translator.cpp
    src/Core/Translator.hpp

    src/Editor/CodeEditor.cpp
    src/Editor/CodeEditor.hpp
    src/Editor/CodeEditorSideBar.cpp
    src/Editor/CodeEditorSideBar.hpp
    src/Editor/FakeVimProxy.cpp
    src/Editor/FakeVimProxy.hpp 
    src/Editor/FakeVimCommands.cpp
    src/Editor/FakeVimCommands.hpp
    src/Editor/HighLighter.cpp
    src/Editor/HighLighter.hpp
    src/Editor/KSHRepository.cpp
    src/Editor/KSHRepository.hpp
    src/Editor/LanguageRepository.cpp
    src/Editor/LanguageRepository.hpp

    src/Extensions/CFTool.cpp
    src/Extensions/CFTool.hpp
    src/Extensions/ClangFormatter.cpp
    src/Extensions/ClangFormatter.hpp
    src/Extensions/CodeFormatter.cpp
    src/Extensions/CodeFormatter.hpp
    src/Extensions/CompanionServer.cpp
    src/Extensions/SubmissionStore.cpp
    src/Extensions/CompanionServer.hpp
    src/Extensions/LanguageServer.cpp
    src/Extensions/LanguageServer.hpp
    src/Extensions/WakaTime.cpp
    src/Extensions/WakaTime.hpp
    src/Extensions/YAPFormatter.cpp
    src/Extensions/YAPFormatter.hpp

    src/Settings/CodeSnippetsPage.cpp
    src/Settings/CodeSnippetsPage.hpp
    src/Settings/DefaultPathManager.cpp
    src/Settings/DefaultPathManager.hpp
    src/Settings/FileProblemBinder.cpp
    src/Settings/FileProblemBinder.hpp
    src/Settings/FontItem.cpp
    src/Settings/FontItem.hpp
    src/Settings/ParenthesesPage.cpp
    src/Settings/ParenthesesPage.hpp
    src/Settings/PathItem.cpp
    src/Settings/PathItem.hpp
    src/Settings/PreferencesGridPage.cpp
    src/Settings/PreferencesGridPage.hpp
    src/Settings/PreferencesHomePage.cpp
    src/Settings/PreferencesHomePage.hpp
    src/Settings/PreferencesPage.cpp
    src/Settings/PreferencesPage.hpp
    src/Settings/PreferencesPageTemplate.cpp
    src/Settings/PreferencesPageTemplate.hpp
    src/Settings/PreferencesWindow.cpp
    src/Settings/PreferencesWindow.hpp
    src/Settings/SettingsManager.cpp
    src/Settings/SettingsManager.hpp
    src/Settings/SettingsUpdater.cpp
    src/Settings/SettingsUpdater.hpp
    src/Settings/ShortcutItem.cpp
    src/Settings/ShortcutItem.hpp
    src/Settings/StringListsItem.cpp
    src/Settings/StringListsItem.hpp
    src/Settings/ValueWrapper.cpp
    src/Settings/ValueWrapper.hpp

    src/Telemetry/UpdateChecker.cpp
    src/Telemetry/UpdateChecker.hpp

    src/Util/FileUtil.cpp
    src/Util/FileUtil.hpp
    src/Util/CompileHints.cpp
    src/Util/CompileHints.hpp
    src/Util/Snippets.cpp
    src/Util/TestImport.cpp
    src/Util/TestImport.hpp
    src/Util/TestGenerator.cpp
    src/Util/TestGenerator.hpp
    src/Util/ProgramRunner.cpp
    src/Util/ProgramRunner.hpp
    src/Util/AiClient.cpp
    src/Util/AiClient.hpp
    src/Widgets/AiPermission.cpp
    src/Widgets/AiPermission.hpp
    src/Widgets/AiServicePicker.cpp
    src/Widgets/AiServicePicker.hpp
    src/Widgets/ExplanationPanel.cpp
    src/Widgets/ExplanationPanel.hpp
    src/Widgets/ComplexityPanel.cpp
    src/Widgets/ComplexityPanel.hpp
    src/Widgets/TestGeneratorDialog.cpp
    src/Widgets/TestGeneratorDialog.hpp
    src/Util/MacTextExtract.hpp
    src/Util/Snippets.hpp
    src/Util/Singleton.hpp
    src/Util/Util.cpp
    src/Util/Util.hpp

    src/Widgets/ContestDialog.cpp
    src/Widgets/ContestDialog.hpp
    src/Widgets/DiffViewer.cpp
    src/Widgets/DiffViewer.hpp
    src/Widgets/RichTextCheckBox.cpp
    src/Widgets/RichTextCheckBox.hpp
    src/Widgets/Stopwatch.cpp
    src/Widgets/Stopwatch.hpp
    src/Widgets/StressTesting.cpp
    src/Widgets/StressTesting.hpp
    src/Widgets/SupportUsDialog.cpp
    src/Widgets/SupportUsDialog.hpp
    src/Widgets/TestCase.cpp
    src/Widgets/TestCase.hpp
    src/Widgets/TestCaseEdit.cpp
    src/Widgets/TestCaseEdit.hpp
    src/Widgets/TestCases.cpp
    src/Widgets/TestCases.hpp
    src/Widgets/UpdatePresenter.cpp
    src/Widgets/UpdatePresenter.hpp
    src/Widgets/UpdateProgressDialog.cpp
    src/Widgets/UpdateProgressDialog.hpp

    src/application.cpp
    src/application.hpp
    src/appwindow.cpp
    src/appwindow.hpp
    src/mainwindow.cpp
    src/mainwindow.hpp

    src/SignalHandler.cpp
    src/SignalHandler.hpp

    src/main.cpp

    ui/appwindow.ui
    ui/mainwindow.ui

    ${CMAKE_BINARY_DIR}/generated/version.hpp
    ${CMAKE_BINARY_DIR}/generated/SettingsHelper.hpp
    src/Settings/SettingsInfo.hpp
    ${CMAKE_BINARY_DIR}/generated/SettingsInfo.cpp

    ${RESOURCES}
    assets/appicon.rc)

include_directories("generated/")
include_directories("src/")

target_link_libraries(cpeditor PRIVATE LSPClient)
target_link_libraries(cpeditor PRIVATE Qt6::Network)
target_link_libraries(cpeditor PRIVATE Qt6::Widgets)
target_link_libraries(cpeditor PRIVATE Qt6::Core5Compat)
target_link_libraries(cpeditor PRIVATE QtFindReplaceDialog)
target_link_libraries(cpeditor PRIVATE SingleApplication)
target_link_libraries(cpeditor PRIVATE fakevim)
target_link_libraries(cpeditor PRIVATE QHttp)
target_link_libraries(cpeditor PRIVATE diff_match_patch)
target_link_libraries(cpeditor PRIVATE KF6::SyntaxHighlighting)

if(MSVC)
  target_compile_options(cpeditor PUBLIC "/utf-8")
endif(MSVC)

# Reading PDFs (PDFKit), images (Vision) and power management: macOS code in Objective-C++
if(APPLE)
  target_sources(cpeditor PRIVATE src/Util/MacTextExtract.mm)
  set_source_files_properties(src/Util/MacTextExtract.mm PROPERTIES LANGUAGE CXX COMPILE_OPTIONS "-x;objective-c++;-fobjc-arc")
  target_link_libraries(cpeditor PRIVATE "-framework Foundation" "-framework PDFKit" "-framework Vision"
                        "-framework ImageIO" "-framework CoreGraphics" "-framework Security")
else()
  target_sources(cpeditor PRIVATE src/Util/MacTextExtractStub.cpp)
endif()

if(APPLE AND CMAKE_BUILD_TYPE STREQUAL "Release")
  # Optimise the whole program at link time (faster UI code paths)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT CPEDITOR_IPO_SUPPORTED OUTPUT CPEDITOR_IPO_ERROR LANGUAGES CXX)
  if(CPEDITOR_IPO_SUPPORTED)
    set_property(TARGET cpeditor PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
  endif()
  # Tune for Apple Silicon (M1 and newer) when building only for arm64
  if(CMAKE_SYSTEM_PROCESSOR STREQUAL "arm64" AND NOT CMAKE_OSX_ARCHITECTURES MATCHES "x86_64")
    target_compile_options(cpeditor PRIVATE -mcpu=apple-m1)
  endif()
endif()

if(APPLE)
  set_target_properties(cpeditor
    PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/cmake/Info.plist.in
    RESOURCE "dist/mac/cpeditor.icns"
  )
endif()

if(UNIX AND NOT APPLE)
  include(GNUInstallDirs)
  install(TARGETS cpeditor
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
  install(FILES dist/linux/cpeditor.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES resources/icon.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps RENAME cpeditor.png)
  install(FILES dist/linux/cpeditor.appdata.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
endif()
