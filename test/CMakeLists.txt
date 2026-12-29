cmake_minimum_required(VERSION 3.25.1)

set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

if(NOT WIN32)
    include(${CMAKE_SOURCE_DIR}/src/cmake/EnableSanitizers.cmake)
endif()

find_package(Qt6 6.8.2 REQUIRED COMPONENTS Test Network Gui Widgets)

# No test calls QFINDTESTDATA, and the checkout paths Qt Test would otherwise
# define on every test compile keep ccache from sharing objects between worktrees
set(QT_SKIP_DEFAULT_TESTCASE_DIRS ON)

# On Windows Qt diverts QTest's stdout to OutputDebugString unless it believes
# stderr has a console attached, which an MSYS2 shell or a CI runner does not give
# it, so a failing test reports an exit code and nothing else (#9747). Deferred so
# that tests registered further down the file are covered too; TESTS does not
# descend into subdirectories, hence the second call in functional_tests. It also
# puts the bundled lua51.dll's directory first on PATH.
function(restore_windows_test_output)
    get_property(registeredTests DIRECTORY PROPERTY TESTS)
    foreach(testName ${registeredTests})
        set_property(TEST ${testName} APPEND PROPERTY ENVIRONMENT "QT_ASSUME_STDERR_HAS_CONSOLE=1")
        # Unless built beside the bundled lua51.dll, a test would load the MSYS2
        # one from PATH instead
        if(WIN32 AND TARGET lua51)
            set_property(TEST ${testName} APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:lua51>")
        endif()
    endforeach()
endfunction()
cmake_language(DEFER CALL restore_windows_test_output)

# LuaGlobal.lua needs the rocks luarocks installed (yajl first), and on Windows
# nothing puts them on the embedded interpreter's search path unless whoever runs
# ctest has exported LUA_PATH and LUA_CPATH themselves (#9749). Appended, so paths
# already exported still come first, and ";;" keeps Lua's default paths.
find_program(LUAROCKS_EXECUTABLE luarocks)
if(LUAROCKS_EXECUTABLE)
    set(luarocksCommand "${LUAROCKS_EXECUTABLE}")
    cmake_path(GET LUAROCKS_EXECUTABLE EXTENSION luarocksExtension)
    if(WIN32 AND NOT luarocksExtension)
        # MSYS2's luarocks is a Lua script with no extension, which Windows cannot start
        find_program(LUAROCKS_LUA_INTERPRETER lua)
        set(luarocksCommand "${LUAROCKS_LUA_INTERPRETER}" "${LUAROCKS_EXECUTABLE}")
    endif()
    foreach(pathKind path cpath)
        execute_process(COMMAND ${luarocksCommand} --lua-version 5.1 path --lr-${pathKind}
            OUTPUT_VARIABLE luarocksPath
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE luarocksResult
            ERROR_QUIET)
        if(luarocksResult EQUAL 0 AND luarocksPath)
            string(TOUPPER "${pathKind}" pathKindUpper)
            # Escaped, as a test property is a list and Lua's separator is CMake's
            string(REPLACE ";" "\\;" "MUDLET_TEST_LUA_${pathKindUpper}" "${luarocksPath}")
        endif()
    endforeach()
endif()

# Deferred, and per directory, for the same reason as restore_windows_test_output().
function(add_luarocks_paths_to_tests)
    get_property(registeredTests DIRECTORY PROPERTY TESTS)
    foreach(testName ${registeredTests})
        foreach(variable LUA_PATH LUA_CPATH)
            if(MUDLET_TEST_${variable})
                set_property(TEST ${testName} APPEND PROPERTY ENVIRONMENT_MODIFICATION "${variable}=string_append:\\;${MUDLET_TEST_${variable}}\\;\\;")
            endif()
        endforeach()
    endforeach()
endfunction()
cmake_language(DEFER CALL add_luarocks_paths_to_tests)

# Where a test's config root goes. CredentialManager and SecureStringUtils write
# per-profile encryption keys and passwords under QStandardPaths::AppConfigLocation
# without asking Mudlet where its config root is, so for a QTEST_MAIN program that
# is a directory named after the test class in the home directory of whoever runs
# it - a path no source scan can recognise and nothing in the test tree names
# (#10777). Pointing it at a directory of the build tree instead costs the tests
# that already redirect nothing, since qputenv() in initTestCase() overrides it.
#
# On Linux the lever is XDG_CONFIG_HOME. macOS never reads it: AppConfigLocation there is
# NSSearchPathForDirectoriesInDomains(NSLibraryDirectory, NSUserDomainMask) plus
# "/Preferences" and the application name, so the lever is CFFIXED_USER_HOME, the
# home directory override CoreFoundation resolves that call against. It has to be
# set before Foundation first answers - here, or by a grouped binary's main()
# (functional_tests/GroupedTestMain.cpp) run by hand - and not by the test, which
# is why the per-test qputenv() in initTestCase() covers Linux only, and why HomeUntouchedTest checks this redirect
# rather than trusting it (test/ci/home-untouched-test.sh). Windows has no such
# override - SHGetKnownFolderPath reads no environment - so it stays uncovered.
#
# For XDG this is a backstop and not the mechanism: a build-tree
# directory outlives the run, where a test's own QTemporaryDir does not - so a test
# still has to redirect for itself to get a config root that is empty at the start
# of every run. setupConfig() is unaffected either way: it takes $XDG_CONFIG_HOME/mudlet
# only when that directory holds profiles/ (see MudletApp::xdgConfigDir()), which this does
# not create - deliberately, since seeding the opt-in here would give a test that
# forgets a config root that accumulates profiles between runs, which is the
# collision #9999 was about.
#
# Deferred, and per directory, for the same reason as restore_windows_test_output().
function(sandbox_test_config_dirs)
    get_property(registeredTests DIRECTORY PROPERTY TESTS)
    foreach(testName ${registeredTests})
        set(testConfigDir "${CMAKE_CURRENT_BINARY_DIR}/xdg-config/${testName}")
        set_property(TEST ${testName} APPEND PROPERTY ENVIRONMENT "XDG_CONFIG_HOME=${testConfigDir}")
        # TLuaInterpreter::loadGlobal() writes its bytecode cache under CacheLocation
        set_property(TEST ${testName} APPEND PROPERTY ENVIRONMENT "XDG_CACHE_HOME=${CMAKE_CURRENT_BINARY_DIR}/xdg-cache/${testName}")
        if(APPLE)
            # CoreFoundation is handed a home directory rather than a config root,
            # and one that has to exist - Qt creates a config root on the way to
            # writing into it, and no one creates a home
            #
            # The Security framework reads this home too, so a test run has no login
            # keychain to reach: reads answer "not found", but a write asks the person
            # who ran the suite whether to reset their keychain to defaults. A test that
            # writes to the store has to leave that alone on macOS - see
            # CredentialManagerKeychainTest::initTestCase().
            file(MAKE_DIRECTORY "${testConfigDir}")
            set_property(TEST ${testName} APPEND PROPERTY ENVIRONMENT "CFFIXED_USER_HOME=${testConfigDir}")
        endif()
    endforeach()
endfunction()
cmake_language(DEFER CALL sandbox_test_config_dirs)

# Every test here that links the Mudlet library shares one executable, the way
# the functional tests share one per subsystem: each link costs a build tree
# ~340MB and a link step, and none of that is per-test. A new test goes in this
# list and writes MUDLET_GROUPED_TEST_MAIN() (or MUDLET_GROUPED_TEST_GUILESS_MAIN())
# rather than QTEST_MAIN(), with a class named after its file - see
# functional_tests/GroupedTest.h. Each still runs as its own ctest case and process.
set(UNIT_TESTS
    TEntityResolverTest
    TEntityHandlerTest
    LuaLiteralTest
    UntrustedTextTest
    TLinkStoreTest
    TMxpTagParserTest
    TMxpSendTagHandlerTest
    TMxpLinkTagHandlerTest
    TMxpEntityTagHandlerTest
    TMxpFrameDestTagHandlerTest
    TMxpVersionTagTest
    MudletAppClientNameTest
    TMxpFormattingTagsTest
    TMxpCustomElementTagHandlerTest
    TMxpModeSecurityTest
    TMxpEdgeCasesTest
    TMxpElementDefinitionHandlerTest
    TLuaInterfaceTest
    EventLoopPumpTest
    TVariableEditorTest
    SecureStringUtilsTest
    CredentialManagerTest
    CredentialManagerKeychainTest
    OAuthClientFlowTest
    DiscordTest
    TTextEditBlinkTest
    TAreaSpanIndexTest
    TAreaZLevelIndexTest
    TAreaGridIndexTest
    TKeySequenceEditTest
    TScrollBoxWidgetTest
    TEncodingHelperTest
    PasswordMigrationTest
    TMediaPathTraversalTest
    TAudioMixerMixTest
    ProfileNameValidationTest
    DesktopFileNameTest
    XmlImportReaderTest
    TcpRoundTripTimeTest
)

# The MCP server only lands in the Mudlet library when configured with USE_MCPSERVER, so
# its test is gated the same way. Qt6::HttpServer reaches it through that library.
if(USE_MCPSERVER)
    list(APPEND UNIT_TESTS TMCPServerTest)
    list(APPEND UNIT_TESTS TMCPBridgeTest)
endif()

mudlet_add_test_pch_provider(mudlet_unit_test_pch)

list(TRANSFORM UNIT_TESTS APPEND .cpp OUTPUT_VARIABLE unitTestSources)
add_executable(unit_tests ${CMAKE_CURRENT_SOURCE_DIR}/functional_tests/GroupedTestMain.cpp ${unitTestSources})
target_include_directories(unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/functional_tests)
mudlet_reuse_test_pch(unit_tests mudlet_unit_test_pch)
add_dependencies(unit_tests ${LIB_MUDLET_APP_TARGET})
# mudlet_lsan_hooks has to be linked explicitly, see src/CMakeLists.txt
target_link_libraries(unit_tests PRIVATE Qt6::Test ${LIB_MUDLET_APP_TARGET} mudlet_lsan_hooks)

foreach(test_name ${UNIT_TESTS})
    add_test(NAME ${test_name} COMMAND $<TARGET_FILE:unit_tests> ${test_name})
    set_tests_properties(${test_name} PROPERTIES
        ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
    )
endforeach()

# A regression in what EventLoopPumpTest covers hangs rather than fails, so cap
# it well under ctest's default 25 minutes. The same goes for the coordinate
# limit cases in TAreaGridIndexTest, which never return once a viewport scan
# stops terminating.
set_tests_properties(EventLoopPumpTest TAreaGridIndexTest PROPERTIES TIMEOUT 60)

if(USE_MCPSERVER)
    # The end-to-end cases pipe JSON-RPC through a real `mudlet --mcp-bridge` process,
    # so the test needs the application binary itself, not just the library.
    # On the one file that reads it, so the rest of the binary's objects stay
    # free of build-tree paths and ccache can share them between worktrees.
    set_property(SOURCE TMCPBridgeTest.cpp
        APPEND PROPERTY COMPILE_DEFINITIONS MUDLET_BINARY_PATH="$<TARGET_FILE:mudlet_executable>")
    add_dependencies(unit_tests mudlet_executable)
    # TMCPBridgeTest's refusal case; it replaces fchmod() for the whole binary
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_sources(unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/functional_tests/FchmodRefusal.cpp)
        target_compile_definitions(unit_tests PRIVATE MUDLET_FCHMOD_REFUSAL)
        target_link_libraries(unit_tests PRIVATE ${CMAKE_DL_LIBS})
    endif()
endif()

# TKeySequenceEditTest's focus traversal cases need an active window, which an X
# server with no window manager never gives them, so a plain `xvfb-run ctest`
# reported two failures that meant nothing and cost the activation timeout twice
# (#9575). The offscreen platform synthesises activation, and is already how the
# Linux CI job runs the whole suite. Only on X11: macOS and Windows have a real
# window manager, and running there natively is the only coverage of platform
# focus traversal there is. APPEND so the sanitizer setting above survives.
if(UNIX AND NOT APPLE)
    set_property(TEST TKeySequenceEditTest APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# Every ctest run has a display that can activate a window, one way or the other,
# so a skipped traversal case there is a regression and not an environment. Only
# somebody running the binary by hand on a bare X server is allowed the skip.
set_property(TEST TKeySequenceEditTest APPEND PROPERTY ENVIRONMENT "MUDLET_REQUIRE_WINDOW_ACTIVATION=1")

# The two macOS usage strings, read back out of the bundle that was built rather
# than out of the template they come from. A build-system change that dropped
# either would be found by a player, whose Mudlet is killed by macOS the moment
# speech asks for the microphone - see test/check-macos-usage-strings.cmake.
if(APPLE)
    add_test(NAME MacOSUsageStringsTest
        COMMAND ${CMAKE_COMMAND}
            "-DBUNDLE_PLIST=$<TARGET_BUNDLE_DIR:mudlet_executable>/Contents/Info.plist"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/check-macos-usage-strings.cmake")
endif()

# Which releases' notes the update offer shows. Built from the updater sources
# rather than linked against the Mudlet library, because the library only
# contains them when configured with USE_UPDATER.
add_executable(ReleaseChangelogSpanTest
    ReleaseChangelogSpanTest.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/Feed.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/Release.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/SemVer.cpp
)
target_link_libraries(ReleaseChangelogSpanTest PRIVATE Qt6::Test Qt6::Network Qt6::Gui)
add_test(NAME ReleaseChangelogSpanTest COMMAND $<TARGET_FILE:ReleaseChangelogSpanTest>)
set_tests_properties(ReleaseChangelogSpanTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
)

# The IRC client's message formatting. Built from the one source it covers rather
# than linked against the Mudlet library: the formatter is static and reaches for
# nothing but communi, so this needs neither the library nor the ~250MB a link
# against it costs every build tree.
add_executable(IrcMessageFormatterTest
    IrcMessageFormatterTest.cpp
    ${CMAKE_SOURCE_DIR}/src/ircmessageformatter.cpp
)
target_include_directories(IrcMessageFormatterTest PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(IrcMessageFormatterTest PRIVATE Qt6::Test communi)
# Compiled here at build time: translations/ only runs lrelease when CMake configures,
# so its copy goes stale after an edit to the .ts
find_package(Qt6LinguistTools 6.8.2 REQUIRED)
set(IRC_TEST_EN_US_QM "${CMAKE_CURRENT_BINARY_DIR}/mudlet_en_US.qm")
add_custom_command(
    OUTPUT ${IRC_TEST_EN_US_QM}
    COMMAND Qt6::lrelease -silent ${CMAKE_SOURCE_DIR}/translations/translated/mudlet_en_US.ts -qm ${IRC_TEST_EN_US_QM}
    DEPENDS ${CMAKE_SOURCE_DIR}/translations/translated/mudlet_en_US.ts
)
target_sources(IrcMessageFormatterTest PRIVATE ${IRC_TEST_EN_US_QM})
target_compile_definitions(IrcMessageFormatterTest PRIVATE MUDLET_EN_US_QM="${IRC_TEST_EN_US_QM}")
add_test(NAME IrcMessageFormatterTest COMMAND $<TARGET_FILE:IrcMessageFormatterTest>)
set_tests_properties(IrcMessageFormatterTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
)

# What communi makes of the multi-line numerics an IRC server sends, including
# the ones it sends out of order. Needs nothing but communi for the same reason
# the formatter test above does not.
add_executable(IrcMessageComposerTest IrcMessageComposerTest.cpp)
target_link_libraries(IrcMessageComposerTest PRIVATE Qt6::Test Qt6::Network communi)
add_test(NAME IrcMessageComposerTest COMMAND $<TARGET_FILE:IrcMessageComposerTest>)
set_tests_properties(IrcMessageComposerTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
    TIMEOUT 60
)

# The application style's kept Fusion title bar icons. Built from the one source it
# covers, which needs nothing but Qt Widgets, and Qt D-Bus where it detects screen readers.
add_executable(MudletProxyStyleDockTitleTest
    MudletProxyStyleDockTitleTest.cpp
    ${CMAKE_SOURCE_DIR}/src/MudletProxyStyle.cpp
)
target_include_directories(MudletProxyStyleDockTitleTest PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(MudletProxyStyleDockTitleTest PRIVATE Qt6::Test Qt6::Widgets)
if(UNIX AND NOT APPLE)
  find_package(Qt6 COMPONENTS DBus REQUIRED)
  target_link_libraries(MudletProxyStyleDockTitleTest PRIVATE Qt6::DBus)
endif()
add_test(NAME MudletProxyStyleDockTitleTest COMMAND $<TARGET_FILE:MudletProxyStyleDockTitleTest>)
set_tests_properties(MudletProxyStyleDockTitleTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0;QT_QPA_PLATFORM=offscreen"
)

add_executable(LayoutMirrorTest
    LayoutMirrorTest.cpp
    ${CMAKE_SOURCE_DIR}/src/FlowLayout.cpp
    ${CMAKE_SOURCE_DIR}/src/PairGridLayout.cpp
)
target_include_directories(LayoutMirrorTest PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(LayoutMirrorTest PRIVATE Qt6::Test Qt6::Widgets)
if(UNIX AND NOT APPLE)
  target_link_libraries(LayoutMirrorTest PRIVATE Qt6::DBus)
endif()
add_test(NAME LayoutMirrorTest COMMAND $<TARGET_FILE:LayoutMirrorTest>)
set_tests_properties(LayoutMirrorTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0;QT_QPA_PLATFORM=offscreen"
)

add_executable(CrashReportUploadTest
    CrashReportUploadTest.cpp
    ${CMAKE_SOURCE_DIR}/src/crash_reporter/sendCrashReport.cpp
)
target_include_directories(CrashReportUploadTest PRIVATE ${CMAKE_SOURCE_DIR}/src/crash_reporter)
target_link_libraries(CrashReportUploadTest PRIVATE Qt6::Test Qt6::Network)
add_test(NAME CrashReportUploadTest COMMAND $<TARGET_FILE:CrashReportUploadTest>)
set_tests_properties(CrashReportUploadTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
    TIMEOUT 60
)

# DiscordTest checks the Lua API permission gating contract by scanning the source
set_property(SOURCE DiscordTest.cpp APPEND PROPERTY COMPILE_DEFINITIONS MUDLET_SRC_DIR="${CMAKE_SOURCE_DIR}/src")
# XmlImportReaderTest reads every package, profile and map XML in the source tree
set_property(SOURCE XmlImportReaderTest.cpp APPEND PROPERTY COMPILE_DEFINITIONS MUDLET_SRC_DIR="${CMAKE_SOURCE_DIR}/src")
# DesktopFileNameTest reads mudlet.desktop and the Flatpak manifest
set_property(SOURCE DesktopFileNameTest.cpp APPEND PROPERTY COMPILE_DEFINITIONS MUDLET_SRC_DIR="${CMAKE_SOURCE_DIR}/src")

# Whether a distribution package's Mudlet notices a newer one installed over it.
# Built from the one source it covers, which the library only contains when
# configured without USE_UPDATER. utils.h reaches QEnterEvent, hence Qt6::Gui.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(ReplacedBinaryWatcherTest
        ReplacedBinaryWatcherTest.cpp
        ${CMAKE_SOURCE_DIR}/src/ReplacedBinaryWatcher.cpp
    )
    target_include_directories(ReplacedBinaryWatcherTest PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(ReplacedBinaryWatcherTest PRIVATE Qt6::Test Qt6::Gui)
    add_test(NAME ReplacedBinaryWatcherTest COMMAND $<TARGET_FILE:ReplacedBinaryWatcherTest>)
    set_tests_properties(ReplacedBinaryWatcherTest PROPERTIES
        ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
        TIMEOUT 60
    )
endif()

# Which stores move the bundled Lua's write barrier, through the C API and the
# sites no spec reaches. Links that Lua and nothing of Mudlet's.
if(TARGET lua51)
    add_executable(LuaWriteBarrierTest LuaWriteBarrierTest.cpp)
    target_link_libraries(LuaWriteBarrierTest PRIVATE Qt6::Test lua51)
    add_test(NAME LuaWriteBarrierTest COMMAND $<TARGET_FILE:LuaWriteBarrierTest>)
    set_tests_properties(LuaWriteBarrierTest PROPERTIES
        ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
    )
endif()

# Build-file consistency check. Independent of the Mudlet library: it only reads
# src/CMakeLists.txt and the src/ directory, so it does not link LIB_MUDLET_TARGET.
add_executable(CMakeListsConsistencyTest CMakeListsConsistencyTest.cpp)
target_link_libraries(CMakeListsConsistencyTest PRIVATE Qt6::Test)
target_compile_definitions(CMakeListsConsistencyTest PRIVATE MUDLET_SRC_DIR="${CMAKE_SOURCE_DIR}/src")
add_test(NAME CMakeListsConsistencyTest COMMAND $<TARGET_FILE:CMakeListsConsistencyTest>)
set_tests_properties(CMakeListsConsistencyTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
)

# The autocompletion data the script editor offers. It is scraped off the wiki manual,
# so the page's own markup can end up in a function name - #10816 shipped all 669 of
# them with "[edit | edit source]" appended. Only reads the file, so like
# CMakeListsConsistencyTest it links nothing.
add_executable(LuaFunctionListTest LuaFunctionListTest.cpp)
target_link_libraries(LuaFunctionListTest PRIVATE Qt6::Test)
target_compile_definitions(LuaFunctionListTest PRIVATE MUDLET_SRC_DIR="${CMAKE_SOURCE_DIR}/src")
add_test(NAME LuaFunctionListTest COMMAND $<TARGET_FILE:LuaFunctionListTest>)
set_tests_properties(LuaFunctionListTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
)

# Colours written out on the surfaces that have adopted the design language.
# Reads those sources the same way, so it links nothing either.
add_executable(DesignColourLiteralTest DesignColourLiteralTest.cpp)
# Qt6::Gui for QColor::colorNames(), which is where the colour names it looks
# for come from rather than a list kept by hand in the test
target_link_libraries(DesignColourLiteralTest PRIVATE Qt6::Test Qt6::Gui)
target_compile_definitions(DesignColourLiteralTest PRIVATE MUDLET_SRC_DIR="${CMAKE_SOURCE_DIR}/src")
add_test(NAME DesignColourLiteralTest COMMAND $<TARGET_FILE:DesignColourLiteralTest>)
set_tests_properties(DesignColourLiteralTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
)

# The version comparison every update offer is decided by. Built from the one
# updater source it covers rather than linked against the Mudlet library, because
# the library only contains it when configured with USE_UPDATER - which CI's
# -testing builds are not. utils.h reaches QEnterEvent, hence Qt6::Gui.
add_executable(SemVerTest
    SemVerTest.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/SemVer.cpp
)
target_link_libraries(SemVerTest PRIVATE Qt6::Test Qt6::Gui)
add_test(NAME SemVerTest COMMAND $<TARGET_FILE:SemVerTest>)
set_tests_properties(SemVerTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
)

# Pairing of a release's assets with its SHA256SUMS.txt. Built from the updater
# sources rather than linked against the Mudlet library, because the library only
# contains them when configured with USE_UPDATER.
add_executable(ReleaseChecksumPairingTest
    ReleaseChecksumPairingTest.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/Feed.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/Release.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/SemVer.cpp
)
target_link_libraries(ReleaseChecksumPairingTest PRIVATE Qt6::Test Qt6::Network Qt6::Gui)
add_test(NAME ReleaseChecksumPairingTest COMMAND $<TARGET_FILE:ReleaseChecksumPairingTest>)
set_tests_properties(ReleaseChecksumPairingTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
)

# Which releases the updater offers as an update. Built from the updater sources
# rather than linked against the Mudlet library, because the library only
# contains them when configured with USE_UPDATER.
add_executable(ReleasePlatformAssetTest
    ReleasePlatformAssetTest.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/Feed.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/Release.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/SemVer.cpp
)
target_link_libraries(ReleasePlatformAssetTest PRIVATE Qt6::Test Qt6::Network Qt6::Gui)
add_test(NAME ReleasePlatformAssetTest COMMAND $<TARGET_FILE:ReleasePlatformAssetTest>)
set_tests_properties(ReleasePlatformAssetTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
)

# Which kinds of UpdateDialog block the Mudlet window. Built from the updater
# sources for the same reason as ReleasePlatformAssetTest.
add_executable(ChangelogDialogModalityTest
    ChangelogDialogModalityTest.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/UpdateDialog.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/update_dialog.ui
    ${CMAKE_SOURCE_DIR}/src/updater/Feed.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/Release.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/ReleaseBuildTime.cpp
    ${CMAKE_SOURCE_DIR}/src/updater/SemVer.cpp
)
set_target_properties(ChangelogDialogModalityTest PROPERTIES AUTOUIC ON)
target_link_libraries(ChangelogDialogModalityTest PRIVATE Qt6::Test Qt6::Network Qt6::Widgets)
add_test(NAME ChangelogDialogModalityTest COMMAND $<TARGET_FILE:ChangelogDialogModalityTest>)
set_tests_properties(ChangelogDialogModalityTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0;QT_QPA_PLATFORM=offscreen"
)

# The $XDG_CONFIG_HOME opt-in recipe the tests isolate themselves with. Reads the
# test sources at runtime, so like CMakeListsConsistencyTest it links nothing.
add_executable(XdgRecipeConsistencyTest XdgRecipeConsistencyTest.cpp)
target_link_libraries(XdgRecipeConsistencyTest PRIVATE Qt6::Test)
target_compile_definitions(XdgRecipeConsistencyTest PRIVATE MUDLET_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME XdgRecipeConsistencyTest COMMAND $<TARGET_FILE:XdgRecipeConsistencyTest>)
set_tests_properties(XdgRecipeConsistencyTest PROPERTIES
    ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0"
)

# What XdgRecipeConsistencyTest's source scan cannot see: whether the bytes a test
# writes actually stay out of the home directory. Sweeps the real one for a config
# root named after any credential-store test - which covers the sources compiled
# into the grouped functional binaries too, since that needs no binary of its own -
# and runs the standalone ones under a home directory of their own. Not on Windows,
# where there is no shell for it and nothing redirects AppConfigLocation anyway.
if(NOT WIN32)
    add_test(NAME HomeUntouchedTest
        COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/ci/home-untouched-test.sh ${CMAKE_CURRENT_BINARY_DIR}
    )
    # The home sweep reports on what has already run, so it has to run last of the
    # tests that could leave something there - ctest -j otherwise starts it among
    # the first few and it sweeps a home directory nothing has written to yet.
    # Derived from the sources, and by the same rule as the script's own candidates,
    # so a test renamed or added needs no edit here either. A name that is not a
    # registered test is ignored by ctest, which is what lets this cover the sources
    # compiled into the grouped functional binaries without knowing which those are.
    file(GLOB credentialStoreSources ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/functional_tests/*.cpp)
    set(credentialStoreTests)
    foreach(candidateSource ${credentialStoreSources})
        file(STRINGS ${candidateSource} credentialStoreUse REGEX "CredentialManager|SecureStringUtils" LIMIT_COUNT 1)
        if(credentialStoreUse)
            get_filename_component(candidateName ${candidateSource} NAME_WE)
            list(APPEND credentialStoreTests ${candidateName})
        endif()
    endforeach()
    set_tests_properties(HomeUntouchedTest PROPERTIES DEPENDS "${credentialStoreTests}")
endif()

# Checks the release-publishing scripts that keep SHA256SUMS.txt covering every
# release binary - a binary without an entry is one the updater refuses to install
if(NOT WIN32)
    add_test(NAME ReleaseChecksumsTest
        COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/ci/release-checksums-test.sh
    )
endif()

# The updater reads its version from the release tag, so a tag like "Mudlet-5.0"
# stops every existing user being offered the release, silently
if(NOT WIN32)
    add_test(NAME ReleaseTagVersionTest
        COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/ci/release-tag-version-test.sh
    )
endif()

# GitHub refuses release notes over its size limit, and a refused release publishes
# nothing at all
if(NOT WIN32)
    add_test(NAME ReleaseNotesFitTest
        COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/ci/release-notes-fit-test.sh
    )
endif()

# Checks the milestone lookup that add-milestone runs - the one that matched a
# title that no longer existed and assigned nothing for months, without ever
# failing. gh is stubbed, so there is no network and no token
if(NOT WIN32)
    add_test(NAME MilestoneResolutionTest
        COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/ci/milestone-resolution-test.sh
    )
endif()

# The key check in CI/linux-packages/publish is the only automated thing between
# a wrong mudlet.asc and the package trust store of every Mudlet user on Linux,
# and the publishing workflow runs it only when it publishes a release - so
# without this nothing covers it before merge. Linux only, as publish needs a
# newer bash than macOS ships. A skip is reported as one, not as a pass.
if(UNIX AND NOT APPLE)
    add_test(NAME LinuxPackagesKeyTest
        COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/ci/linux-packages-key-test.sh
    )
    set_tests_properties(LinuxPackagesKeyTest PROPERTIES SKIP_RETURN_CODE 77)
endif()

add_subdirectory(functional_tests)

# CI runners are elevated, so nothing there catches a test executable Windows
# refuses to launch for looking like an installer (#9748) - hence this gate,
# whose message spells the heuristic out.
function(mudlet_reject_uac_installer_name name)
    string(TOLOWER "${name}" lowercaseName)
    if(lowercaseName MATCHES "install|setup|update|patch")
        message(FATAL_ERROR
            "'${name}' cannot be used as a test name: Windows takes an unsigned executable whose name "
            "contains '${CMAKE_MATCH_0}' for an installer and refuses to launch it without elevation "
            "(#9748), so ctest reports BAD_COMMAND for it in an ordinary developer shell. Rename the "
            "source file and its target to describe what the test asserts, watching for install, setup, "
            "update and patch as substrings - Dispatch carries one.")
    endif()
endfunction()

function(mudlet_reject_uac_installer_target_names directory)
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target ${targets})
        get_target_property(targetType ${target} TYPE)
        if(NOT targetType STREQUAL "EXECUTABLE")
            continue()
        endif()
        set_property(GLOBAL APPEND PROPERTY mudletUacCheckedExecutables "${target}")
        get_target_property(executableName ${target} OUTPUT_NAME)
        if(NOT executableName)
            set(executableName ${target})
        endif()
        mudlet_reject_uac_installer_name("${executableName}")
    endforeach()

    get_property(subdirectories DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(subdirectory ${subdirectories})
        mudlet_reject_uac_installer_target_names("${subdirectory}")
    endforeach()
endfunction()

# Both passes are needed. Targets carry the name that actually reaches disk,
# OUTPUT_NAME included, but only for the tests this configuration builds:
# NewReleaseDialogTeardownTest, for one, is registered only under USE_UPDATER.
# Source names are what the registration loops derive executable names from,
# and are present whatever the configuration.
function(mudlet_check_test_executable_names directory)
    mudlet_reject_uac_installer_target_names("${directory}")

    get_property(checkedExecutables GLOBAL PROPERTY mudletUacCheckedExecutables)
    if(NOT checkedExecutables)
        message(FATAL_ERROR "The test executable name check found no executables under ${directory}, so it is checking nothing.")
    endif()

    file(GLOB_RECURSE testSources "${directory}/*.cpp")
    if(NOT testSources)
        message(FATAL_ERROR "The test executable name check found no sources under ${directory}, so it is checking nothing.")
    endif()
    foreach(testSource ${testSources})
        get_filename_component(sourceName "${testSource}" NAME_WE)
        mudlet_reject_uac_installer_name("${sourceName}")
    endforeach()
endfunction()

# Deferred rather than called outright, so that targets registered below this
# line, and in subdirectories added below it, are checked as well
cmake_language(DEFER CALL mudlet_check_test_executable_names "${CMAKE_CURRENT_SOURCE_DIR}")
