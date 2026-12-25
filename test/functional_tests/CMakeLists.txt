if(NOT WIN32)
    include(${CMAKE_SOURCE_DIR}/src/cmake/EnableSanitizers.cmake)
endif()

# Defined in the parent test/CMakeLists.txt; TESTS is per-directory, so call it here too.
cmake_language(DEFER CALL restore_windows_test_output)
cmake_language(DEFER CALL sandbox_test_config_dirs)
cmake_language(DEFER CALL add_luarocks_paths_to_tests)

set(FUNCTIONAL_TEST_SOURCES
)

# The updater sources are only built with USE_UPDATER, and on macOS the
# Updater wraps Sparkle instead of creating an UpdateDialog
if(USE_UPDATER AND NOT APPLE)
    list(APPEND FUNCTIONAL_TEST_SOURCES NewReleaseDialogTeardownTest.cpp)
endif()

# dblsqd::Feed itself is built on every platform that has the updater
if(USE_UPDATER)
    list(APPEND FUNCTIONAL_TEST_SOURCES FeedChecksumRaceTest.cpp)
endif()

# Tests that share one executable rather than getting one each. A functional
# test binary statically links mudlet_app and costs a build tree ~250MB plus a
# link step, and none of that is per-test - so tests of one subsystem are built
# together and told on the command line which class to run. See GroupedTest.h.
#
# A new test belongs in its subsystem's list below if there is one, and then
# writes MUDLET_GROUPED_TEST_MAIN() rather than QTEST_MAIN(); a subsystem with
# no list yet still belongs in FUNCTIONAL_TEST_SOURCES. A grouped test's class
# name has to match its filename, since that is the name ctest passes on the
# command line and the group binary looks up.

# Windows, consoles and the text they draw
set(WINDOW_GROUP_TEST_SOURCES
    AccessibleToolTipTest.cpp
    AddonControlsTest.cpp
    AnalyseCharactersTest.cpp
    AsciiLineBreakTest.cpp
	TBufferCustomEscapeTest.cpp
    BringWindowToFrontTest.cpp
    ConsoleFootSeamTest.cpp
    ConsoleFootDesignTest.cpp
    BlinkRowRepaintTest.cpp
    ConsoleModelExtractionTest.cpp
    ConsoleTextStyleTest.cpp
    CopyAsImageTest.cpp
    DesignGlyphCacheTest.cpp
    SplitCharacterFormatTest.cpp
    DebugConsoleFilterTest.cpp
    DebugFilterBarGlyphTest.cpp
    FrontendRefreshSeamTest.cpp
    CommandLineKeyHandlingTest.cpp
    PaintPacerTest.cpp
    TextSelectionTest.cpp
    LinkInteractionTest.cpp
    ConsoleAnnouncementsTest.cpp
    DocumentStyleTest.cpp
    ParagraphLayoutTest.cpp
    DocumentViewTest.cpp
    DocumentPanesTest.cpp
    DocumentSelectionTest.cpp
    DocumentLinksTest.cpp
    DocumentTablesTest.cpp
    DocumentTableViewTest.cpp
    DocumentCaretTest.cpp
    DocumentAccessibleTextTest.cpp
    DocumentAnnouncementsTest.cpp
    DocumentMarksTest.cpp
    DocumentSectionsTest.cpp
    MainWindowViewTest.cpp
    PasswordEntryTest.cpp
    DetachedWindowMenuShortcutsTest.cpp
    FramePacingTest.cpp
    DockWidgetWithoutProfileTest.cpp
    GlyphCacheTest.cpp
    GlyphOverflowTest.cpp
    HyperlinkModelSplitTest.cpp
    HostConsolePrintTest.cpp
    DetachedWindowTabActivityTest.cpp
    AboutDialogLicencesTest.cpp
    AboutDialogShellTest.cpp
    AboutMenuReleaseNoticeTest.cpp
    AppearanceBaseStyleTest.cpp
    LabelAccessibleInterfaceTest.cpp
    LabelAnchorInteractionTest.cpp
    MainWindowTitleTest.cpp
    LabelMovieRefusalTest.cpp
    CommandLineSpellCheckTest.cpp
    LabelSvgBackgroundTest.cpp
    CaretNavigationTest.cpp
    CaretPaneTest.cpp
    MainConsoleSelectionTest.cpp
    MainToolBarGlyphTest.cpp
    MainToolBarStyleTest.cpp
    MenuBarGlyphTest.cpp
    TabDetachThresholdTest.cpp
    DetachedWindowDiscordButtonTest.cpp
    MainWindowSizeReportTest.cpp
    MainCommandLinePlacementTest.cpp
    CommandLineScrollRangeTest.cpp
    CommandLineColorTest.cpp
    DetachedWindowOwnershipTest.cpp
    SpeechAcrossProfilesTest.cpp
    MudletProxyStyleTest.cpp
    DarkThemeToolBarExtensionTest.cpp
    ComboListWheelTest.cpp
    DarkThemeItemCheckTest.cpp
    MxpFramePlacementTest.cpp
    MxpDestFrameClearTest.cpp
    LabelBackgroundPaintTest.cpp
    MxpWatchdogBufferLifetimeTest.cpp
    NarrowWindowWrapTest.cpp
    NotepadTest.cpp
    NotepadShellTest.cpp
    PackageManagerShellTest.cpp
    TabActivityMarkTest.cpp
    MenuShortcutTeardownTest.cpp
    NawsWidthReportTest.cpp
    DetachedWindowToolBarIconSizeTest.cpp
    DetachedWindowToolBarVisibilityTest.cpp
    DetachedWindowMuteStateTest.cpp
    DetachedWindowFullScreenTest.cpp
    DetachedWindowPlacementTest.cpp
    DetachedWindowToggleStateTest.cpp
    GlobalSettingsFlushTest.cpp
    AppFrontendAsyncTest.cpp
    PastedLinkStateTest.cpp
    ProfileSwitchMiniconsoleTest.cpp
    RecolouredLineCacheTest.cpp
    TextEditAccessibleInterfaceTest.cpp
    TrackedLinkTrimTest.cpp
    ProfileSwitchShortcutTest.cpp
    ProfileTabBarStyleTest.cpp
    ProfileTabLabelTest.cpp
    ProfileTabWidthTest.cpp
    SubCommandLineLifetimeTest.cpp
    ReplaySpeedClampTest.cpp
    WindowBackgroundTest.cpp
    WindowLayoutSaveTest.cpp
    WindowStateGettersTest.cpp
    WindowStaysOnTopTest.cpp
    ConsoleSearchBarTest.cpp
    WrapLineRewrapTest.cpp
    ScrollLostOnPartialRepaintTest.cpp
    ScrollUpShortBufferTest.cpp
    HorizontalWheelScrollTest.cpp
    TextZoomTest.cpp
    ScrollBarContrastTest.cpp
    ScriptFileDialogTest.cpp
    OpaqueConsolePaintTest.cpp
    ConnectButtonIconsTest.cpp
    PrimaryButtonStatesTest.cpp
    UnderlinedTabStripTest.cpp
)

# Profiles: their config dir, their folders, and loading, saving and deleting them
set(PROFILE_GROUP_TEST_SOURCES
    CloseDuringProfileLoadTest.cpp
    ConfigDirOverrideTest.cpp
    ConnectionDialogCrashTest.cpp
    ConnectionDialogDateFormatTest.cpp
    ConnectionDialogEscapeTest.cpp
    ConnectionDialogFocusTest.cpp
    ConnectionDialogHistorySizeTest.cpp
    ConnectionDialogInitialSelectionTest.cpp
    ConnectionDialogKeychainWaitTest.cpp
    ConnectionDialogNewProfileTest.cpp
    ConnectionDialogNoticeLayoutTest.cpp
    ConnectionDialogOfflineProfileTest.cpp
    ConnectionDialogOpenProfileTest.cpp
    ConnectionDialogSecureSettingTest.cpp
    ConnectionDialogStyleTest.cpp
    CredentialFilePermissionsTest.cpp
    DefaultGameDeleteTest.cpp
    DictionaryRoundTripTest.cpp
    ForceCloseTest.cpp
    ProfileCloseGuardTest.cpp
    MissingDisplayFontTest.cpp
    MudletIniLateSettingsTest.cpp
    PasswordStorageSwitchTest.cpp
    PortableRootNoticeTest.cpp
    ProfileDataWriteTest.cpp
    ProfileDeletionSafetyTest.cpp
    ProfileDictionaryTest.cpp
    ProfileFolderNameTest.cpp
    ProfileIniParseErrorTest.cpp
    ProfileLifecycleTest.cpp
    ProfileLoadTempFileTest.cpp
    ProfileRoundTripTest.cpp
    ProfileSaveDiskFullTest.cpp
    ProfileSaveShutdownRaceTest.cpp
    ResetProfileTest.cpp
    SavedVariableFenceTest.cpp
    SelfTestProfileIconTest.cpp
    SpellDictionaryFailureTest.cpp
    TestProfileFirstRunTourTest.cpp
    XMLexportVariablesTest.cpp
    XmlImportStateTest.cpp
)

# Telnet and the other network protocols Mudlet speaks, the escape sequences
# carried over them, and the version identity Mudlet announces over them
set(TELNET_GROUP_TEST_SOURCES
    CsiCursorForwardTest.cpp
    cTelnetBufferTest.cpp
    GMCPCharLoginTest.cpp
    SignInStoreReconcilerTest.cpp
    TelnetAtcpMspTest.cpp
    TelnetLargeBurstTest.cpp
    TelnetLatencyMeasurementTest.cpp
    TelnetLatePasswordTest.cpp
    TelnetBenchmark.cpp
    TelnetCharsetNegotiationTest.cpp
    TelnetChannel102WireTest.cpp
    TelnetGmcpSendEncodingTest.cpp
    CrashTestHookTest.cpp
    TelnetConnectFailureTest.cpp
    TelnetConnectLookupRaceTest.cpp
    TelnetIacEscapingTest.cpp
    MMCPIncomingCallTest.cpp
    DownloadShortWriteTest.cpp
    TelnetNewEnvironTest.cpp
    TelnetPasswordMaskTimeoutTest.cpp
    PasswordEntryPolicyTest.cpp
    TelnetOptionsReportTest.cpp
    ReplayPlaybackControlTest.cpp
    ProxyCredentialsTest.cpp
    TelnetReconnectStateTest.cpp
    TelnetStringSequenceRecoveryTest.cpp
    TelnetTerminalTypeCycleTest.cpp
    TelnetClientNameTest.cpp
    TelnetTlsPromptTest.cpp
    TOscTest.cpp
    MirrorToStdOutTest.cpp
    MsdpMalformedDiagnosticTest.cpp
    MudletAppVersionTest.cpp
    IrcKickDisplayTest.cpp
    IrcMessageGuardTest.cpp
    IrcWindowMarkupTest.cpp
    IrcLuaClientTest.cpp
)

# Triggers and the other scriptable units, and what a running script does to them
set(TRIGGER_GROUP_TEST_SOURCES
    CaptureGroupParkingTest.cpp
    ColorTriggerPaletteTest.cpp
    BigramFilterTest.cpp
    CompileErrorLabelTest.cpp
    CorruptTriggerPatternsTest.cpp
    EmergencyStopResumeTest.cpp
    GetLuaStringTest.cpp
    LazyGlobalsCacheTest.cpp
    MultilineTriggerReentrancyTest.cpp
    PrescanStayOpenRefileTest.cpp
    SetScriptCallbackTest.cpp
    TFeedTriggersRecursionTest.cpp
    TriggerMatchPoolTest.cpp
    TriggerPrescanTest.cpp
    TreeChildTeardownTest.cpp
    TriggerSoundArgumentTest.cpp
    UnitDeferredDeleteTest.cpp
    UnitProcessingDepthTest.cpp
    UnitsReachHostTest.cpp
)

# The script editor, and the trigger, variable and script forms it hosts
set(EDITOR_GROUP_TEST_SOURCES
    ControlSentenceRowTest.cpp
    dlgTriggerEditorUndoRedoTest.cpp
    EdbeeReinitTest.cpp
    EditorActivateActionTest.cpp
    EditorAutoCompleteFocusTest.cpp
    EditorCaretReadingTest.cpp
    EditorChromeTest.cpp
    EditorClipboardXmlTest.cpp
    EditorEmergencyStopTest.cpp
    EditorBannerViewSwitchTest.cpp
    EditorCodeHeadingTest.cpp
    EditorColumnAlignmentTest.cpp
    EditorColumnFontTest.cpp
    EditorDefaultSizeTest.cpp
    EditorEventChipRowTest.cpp
    EditorFindBarTest.cpp
    EditorFormShellTest.cpp
    EditorGuidanceTest.cpp
    EditorGeometryWriteGuardTest.cpp
    EditorIconScaleTest.cpp
    EditorErrorLineLinkTest.cpp
    EditorEmptySelectionTest.cpp
    EditorItemXMLHelpersTest.cpp
    ColorTriggerDialogTest.cpp
    EditorKeyCaptureTest.cpp
    EditorKeyGrabShortcutsTest.cpp
    EditorKeyboardFocusTest.cpp
    EditorMinimumSizeTest.cpp
    EditorNoticeGlyphTest.cpp
    EditorNoticeSeamTest.cpp
    EditorOptionsPanelDefaultTest.cpp
    EditorPlacementPersistenceTest.cpp
    EditorReshowTest.cpp
    EditorSplitterRestoreTest.cpp
    EditorStatusBarTest.cpp
    EditorTabAtStartTest.cpp
    EditorTimerIntervalTest.cpp
    EditorToolBarOverflowTest.cpp
    EditorTreeDotClickTest.cpp
    EditorTreeErrorMarkTest.cpp
    EditorTreeHeadingIconTest.cpp
    EditorTreeRowHeightTest.cpp
    EditorTreeSelectionPillTest.cpp
    EditorTriggerOptionsStripTest.cpp
    EditorVariablesFormTest.cpp
    EditorVariablesTreeTest.cpp
    PackageExporterTest.cpp
    EditorWindowPositionTest.cpp
    EventNamesTest.cpp
    FocusFrameContrastTest.cpp
    LuaFunctionListLoadTest.cpp
    MissingEditorThemeTest.cpp
    ReadabilityAuditTest.cpp
    ScriptEventHandlerLifetimeTest.cpp
    EditorAddItemTest.cpp
    EditorFolderViewTest.cpp
    EditorFontTest.cpp
    EditorKeyboardMoveTest.cpp
    EditorLazyCreationTest.cpp
    EditorModuleFolderTest.cpp
    EditorSearchTest.cpp
    TreeWidgetItemMoveTest.cpp
    TriggerEditorDisclosureTest.cpp
    TimerEditorCountdownTest.cpp
    TriggerEditorTest.cpp
    TriggerPatternListLayoutTest.cpp
    VariableEditorWriteBackTest.cpp
)

# The map: its rooms and areas, its file format, and the mapper widget
set(MAP_GROUP_TEST_SOURCES
    AreaComboBoxTest.cpp
    EmbeddedMapperCreationTest.cpp
    MapAutosaveTest.cpp
    MapLabelColourWellTest.cpp
    FloatingMapKeyBindingTest.cpp
    ExitAppearanceTest.cpp
    MapAreaNestingTest.cpp
    MapAreaReassignmentTest.cpp
    MapAreaSelectionTest.cpp
    MapCloseDuringImportTest.cpp
    MapCoordinateLimitTest.cpp
    MapCrossProfileStateTest.cpp
    MapContextMenuLifetimeTest.cpp
    MapDownloadTest.cpp
    MapSmallAreaCenteringTest.cpp
    RoomExitsDialogTest.cpp
    MapLevelOfDetailTest.cpp
    MapMouseInteractionTest.cpp
    MapMoveSelectionDialogTest.cpp
    MapOffscreenCustomLineTest.cpp
    MapPainterTest.cpp
    MapRoomNameVisibilityTest.cpp
    MapFileStatsTest.cpp
    MapCopyTest.cpp
    MapTextLabelCacheTest.cpp
    MapViewAreaListTest.cpp
    MapViewTeardownTest.cpp
    MapLabelRenderTest.cpp
    MapDecalsTest.cpp
    MapExitStubTest.cpp
    MapViewCueTest.cpp
    LuaMapperCueTest.cpp
    MapLockNoOpTest.cpp
    MapLabelDeleteTest.cpp
    MapRevisionTest.cpp
    AreaPropertiesDialogTest.cpp
    RoomPropertiesDialogTest.cpp
    MapperButtonConfigTest.cpp
    MapperPanelTest.cpp
    MapProgressDialogSeamTest.cpp
    MapRoomGeometryTest.cpp
    MapAreaImageExportTest.cpp
    MapRoundTripTest.cpp
    MapSymbolFontTest.cpp
    DioramaLayoutTest.cpp
    RoomAppearanceTest.cpp
    RoomExitsDeletedEditItemTest.cpp
)

# GLWidget, CameraController and GeometryManager are only compiled into the library with the 3D mapper
if(USE_3DMAPPER)
    list(APPEND MAP_GROUP_TEST_SOURCES CameraAngleLimitTest.cpp CameraViewTest.cpp ExitSceneTest.cpp LabelTextureCacheTest.cpp LegacyMapPickTest.cpp LegacyMapZoomTest.cpp Map3DViewEditingTest.cpp Map3DViewInteractionTest.cpp Map3DViewSyncTest.cpp ModernMapperGeometryTest.cpp ModernMapperRenderTest.cpp ModernMapperSceneTest.cpp ModernRoomTextureTest.cpp)
endif()

# Packages and modules: installing them, saving them and removing them
set(PACKAGE_GROUP_TEST_SOURCES
    ActionBarPlacementTest.cpp
    ActionSelfRemovalTest.cpp
    ActionToolbarMenuTest.cpp
    BrokenPackageNoticeTest.cpp
    DefaultPackagesTest.cpp
    DualPackageModuleTest.cpp
    ModuleManagerListingTest.cpp
    ModuleManagerShellTest.cpp
    ModuleSaveTeardownTest.cpp
    ModuleSyncReloadTest.cpp
    ModuleSyncSaveReentryTest.cpp
    MudletWebExportTest.cpp
    MudletWebImportTest.cpp
    PackageDownloadDialogRestyleTest.cpp
    PackageExporterDialogTest.cpp
    PackageExporterShellTest.cpp
    PackageFolderRemovalTest.cpp
    PackageFontsOnRefusedArchiveTest.cpp
    PackageManagerHeadingTest.cpp
    PackageManagerRemovalTest.cpp
    PackageManagerRepositoryLinksTest.cpp
    PackageManagerSearchTest.cpp
    PackageRemovalSaveTeardownTest.cpp
    PackageRepositoryDownloadTest.cpp
    PackageSelfRemovalTest.cpp
    UnzipBadArchiveTest.cpp
)

# Onboarding and in-app guidance: the starter UI, the tutorial invitation,
# the interface tour, the feature callouts and the experienced-player gate
set(STARTERUI_GROUP_TEST_SOURCES
    ExperiencedPlayerGateTest.cpp
    FeatureCalloutTest.cpp
    StarterUiGaugePanelTest.cpp
    StarterUiProtocolCatchUpTest.cpp
    StarterUiSectionsTest.cpp
    StarterUiTriggerCostTest.cpp
    TutorialInvitationFocusTest.cpp
    TutorialInvitationGateTest.cpp
    TutorialInvitationLayoutTest.cpp
    TutorialProfileTest.cpp
    UiTourKeyboardTest.cpp
    UiTourLoginTest.cpp
)

# The settings dialog: its sidebar-and-cards shell, the deep links into it, how
# a change reaches the Host, and what it does with no profile loaded
set(SETTINGS_GROUP_TEST_SOURCES
    EditorThemePairTest.cpp
    SettingsAppearanceTest.cpp
    SettingsBannerTest.cpp
    SettingsDeepLinkTest.cpp
    SettingsDirtyApplyTest.cpp
    SettingsExperimentsTest.cpp
    SettingsHostLifecycleTest.cpp
    SettingsInputLineFontNoticeTest.cpp
    SettingsInstantApplyTest.cpp
    SettingsLiveSyncTest.cpp
    SettingsMapControlsTest.cpp
    SettingsMonospacedFontsTest.cpp
    SettingsPageFlowTest.cpp
    SettingsMmcpFlagsTest.cpp
    SettingsRoundTripTest.cpp
    SettingsSearchTest.cpp
    SettingsShellNavigationTest.cpp
    SettingsSpellCheckEnableTest.cpp
    SettingsThemeFetchErrorTest.cpp
    SidebarToggleTest.cpp
)

# Teardown: who owns a profile's dialogs and windows, and what becomes of them when it closes
set(TEARDOWN_GROUP_TEST_SOURCES
    AppStartupTeardownTest.cpp
    DialogTeardownTest.cpp
    FrontendRoutingContractTest.cpp
    HeadlessHostSmokeTest.cpp
    HeadlessMainConsoleFontTest.cpp
    HeadlessVersionTest.cpp
    HostChildTeardownTest.cpp
    HostManagerAccessorTest.cpp
    HostWidgetDecouplingTest.cpp
    InstanceForwardTest.cpp
)
if(USE_HEADLESS)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionInputTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionPlatformTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionCommandsTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessRunnerTest.cpp HeadlessSessionTest.cpp HeadlessSessionMapTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionOutputTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionAreaTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionCompletionTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionScriptsTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionLinksTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionWindowsTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionPackageUiTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionWindowTextTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES HeadlessSessionTransportTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES BuiltinMudletLuaTest.cpp)
    list(APPEND TEARDOWN_GROUP_TEST_SOURCES PreloadedLuaModuleTest.cpp)
endif()

# Sound, music and video, speech in and out, and the rich presence published to Discord
set(MEDIA_GROUP_TEST_SOURCES
    MediaMuteStateTest.cpp
    SpeechBridgeLuaTest.cpp
    SherpaEngineTest.cpp
    SpeechRecognizerContractTest.cpp
    TMediaAudioOutputTest.cpp
    TDiscordModeTest.cpp
    VideoOutputHideTest.cpp
    TMediaLoopTest.cpp
    TAudioMixerTest.cpp
    TMediaPanTest.cpp
    TtsInterruptingSpeakTest.cpp
    SpeechSilenceTest.cpp
    HeadlessMediaDebugTest.cpp
)

set(FUNCTIONAL_TEST_UTILS
    TelnetServerStub.cpp
    DiscordIpcServerStub.cpp
)

mudlet_add_test_pch_provider(mudlet_functional_test_pch)

# XmlImportStateTest imports every package, profile and map XML in the source tree
set_property(SOURCE XmlImportStateTest.cpp APPEND PROPERTY COMPILE_DEFINITIONS MUDLET_SRC_DIR="${CMAKE_SOURCE_DIR}/src")

# mudlet_lsan_hooks has to be linked explicitly, see src/CMakeLists.txt
macro(add_functional_test_binary target)
    add_executable(${target} ${ARGN} ${FUNCTIONAL_TEST_UTILS})
    mudlet_reuse_test_pch(${target} mudlet_functional_test_pch)
    add_dependencies(${target} ${LIB_MUDLET_APP_TARGET})
    target_link_libraries(${target} PRIVATE Qt6::Test ${LIB_MUDLET_APP_TARGET} mudlet_lsan_hooks)
    set_target_properties(${target} PROPERTIES ENABLE_EXPORTS ON)
endmacro()

# Manual replay tool for verifying mUndoServerWrap against captured game
# output - built but deliberately not registered with ctest:
add_functional_test_binary(UndoServerWrapReplay UndoServerWrapReplay.cpp)

# Report-only perf harness for manual before/after comparisons
# (test/compare-perf-baseline.py runs the built binary directly). Built with the
# functional tests so a binary always exists, but kept OUT of the default ctest
# suite: it feeds a huge fixed corpus many times and makes no timing assertions,
# so running it every CI pipeline only burns minutes. -DREGISTER_PERF_BENCHMARK=ON
# also registers it with ctest.
option(REGISTER_PERF_BENCHMARK "Register the report-only PipelineBenchmark with ctest (it is built either way)" OFF)
add_functional_test_binary(PipelineBenchmark PipelineBenchmark.cpp)
# The 2D mapper's companion. Never registered with ctest at all: it needs a map
# file too big to commit, handed to it in MUDLET_BENCH_MAP, and skips without one.
# The benchmarks stay standalone binaries rather than joining a group, at the
# cost of a link step and ~250MB each, for two reasons. add_grouped_test_binary()
# registers an add_test() per source, so joining one would put an always-skipped
# case into every CI run; and a group binary's layout and static initialisers
# change whenever any unrelated sibling test file does, which is a few percent of
# wall clock landing in numbers whose whole job is to be compared across builds.
add_functional_test_binary(MapRenderBenchmark MapRenderBenchmark.cpp)
# Report-only baseline for the A* speedwalk search and the graph rebuild that
# feeds it, run as
#   MUDLET_BENCH_MAP=/path/to/map.dat QT_QPA_PLATFORM=offscreen ./PathfindBenchmark
# Never registered with ctest at all, because the map it needs is far too big to
# commit and it skips without one.
add_functional_test_binary(PathfindBenchmark PathfindBenchmark.cpp)
if(REGISTER_PERF_BENCHMARK)
    add_test(NAME PipelineBenchmark COMMAND $<TARGET_FILE:PipelineBenchmark>)
    # large corpus fed repeatedly, so allow a generous timeout
    set_tests_properties(PipelineBenchmark PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;MUDLET_TEST_MODE=1;ASAN_OPTIONS=detect_leaks=0"
        LABELS "functional"
        TIMEOUT 600)
endif()

# Tests that run with the leak check off:
# - dlgTriggerEditorUndoRedoTest still leaks, never destroying its
#   dlgTriggerEditor and leaving ~3.4MB of tree-item QIcon/QPixmap behind
# - NewReleaseDialogTeardownTest still leaks, on Qt's one-time system
#   CA-certificate store load on first TLS use, cached for the process lifetime
# - VideoOutputHideTest has to attach a real QVideoWidget to a label, which is the
#   only way to reach the seam it covers. Under the offscreen platform the
#   QVideoWindow inside it leaves its backing store and raster paint engine behind
#   (measured: 22528 bytes over 36 allocations for two widgets, rooted in
#   QVideoWindowPrivate::init and QOffscreenIntegration::createPlatformBackingStore),
#   and deleting the label first does not release them. Suppressing it by name is
#   worse than excluding the case: a suppression matches if ANY frame does, so a
#   leak:QOffscreenIntegration::createPlatformBackingStore line would silence
#   backing-store leaks in every widget test in the tree
set(leakCheckExcludedTests
    dlgTriggerEditorUndoRedoTest
    NewReleaseDialogTeardownTest
    VideoOutputHideTest
)

# Apple's ASan runtime has no LeakSanitizer, so detect_leaks is only meaningful
# where the address or leak sanitizer is actually compiled in
if(NOT APPLE AND "${USE_SANITIZER}" MATCHES "[Aa]ddress|[Ll]eak")
    set(leakCheckAvailable TRUE)
else()
    set(leakCheckAvailable FALSE)
endif()

set(allFunctionalTestNames "")

foreach(test_file ${FUNCTIONAL_TEST_SOURCES})
    get_filename_component(test_name ${test_file} NAME_WE)
    add_functional_test_binary(${test_name} ${test_file})
    add_test(NAME ${test_name} COMMAND $<TARGET_FILE:${test_name}>)
    list(APPEND allFunctionalTestNames ${test_name})
endforeach()

# One executable for the group, but a ctest case each: every test keeps its own
# add_test entry, which names the class for the group binary to run.
macro(add_grouped_test_binary target)
    add_functional_test_binary(${target} GroupedTestMain.cpp ${ARGN})
    # So a functional group run by hand sets MUDLET_TEST_MODE as ctest does; unit_tests runs without it under ctest too
    target_compile_definitions(${target} PRIVATE MUDLET_FUNCTIONAL_TEST_GROUP)
    foreach(grouped_test_file ${ARGN})
        get_filename_component(grouped_test_name ${grouped_test_file} NAME_WE)
        add_test(NAME ${grouped_test_name} COMMAND $<TARGET_FILE:${target}> ${grouped_test_name})
        list(APPEND allFunctionalTestNames ${grouped_test_name})
    endforeach()
endmacro()

add_grouped_test_binary(functional_window_tests ${WINDOW_GROUP_TEST_SOURCES})
add_grouped_test_binary(functional_profile_tests ${PROFILE_GROUP_TEST_SOURCES})
# Not a grouped source: it would get a ctest case of its own. It replaces fchmod() for the whole binary.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(functional_profile_tests PRIVATE FchmodRefusal.cpp)
    target_compile_definitions(functional_profile_tests PRIVATE MUDLET_FCHMOD_REFUSAL)
    target_link_libraries(functional_profile_tests PRIVATE ${CMAKE_DL_LIBS})
endif()
add_grouped_test_binary(functional_telnet_tests ${TELNET_GROUP_TEST_SOURCES})
add_grouped_test_binary(functional_trigger_tests ${TRIGGER_GROUP_TEST_SOURCES})
add_grouped_test_binary(functional_editor_tests ${EDITOR_GROUP_TEST_SOURCES})
add_grouped_test_binary(functional_map_tests ${MAP_GROUP_TEST_SOURCES})
add_grouped_test_binary(functional_package_tests ${PACKAGE_GROUP_TEST_SOURCES})
add_grouped_test_binary(functional_settings_tests ${SETTINGS_GROUP_TEST_SOURCES})
add_grouped_test_binary(functional_starterui_tests ${STARTERUI_GROUP_TEST_SOURCES})
add_grouped_test_binary(functional_teardown_tests ${TEARDOWN_GROUP_TEST_SOURCES})
if(USE_HEADLESS)
    # As a file BuiltinMudletLuaTest registers itself, so that no other test in the binary loads it
    qt_add_binary_resources(builtin_mudlet_lua_rcc "${mudlet_BINARY_DIR}/src/mudlet_lua.qrc"
        DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/mudlet-lua.rcc")
    add_dependencies(functional_teardown_tests builtin_mudlet_lua_rcc)
    set_property(SOURCE BuiltinMudletLuaTest.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS BUILTIN_MUDLET_LUA_RCC="${CMAKE_CURRENT_BINARY_DIR}/mudlet-lua.rcc")
    if(USE_BUILTIN_MUDLET_LUA)
        set_property(SOURCE BuiltinMudletLuaTest.cpp APPEND PROPERTY COMPILE_DEFINITIONS INCLUDE_BUILTIN_MUDLET_LUA)
    endif()
endif()
# HeadlessHostSmokeTest is not given the Discord library, as most headless embedders
# will not have one; its Discord cases run again with the bundled one, given it below
add_test(NAME HeadlessHostSmokeTestWithDiscordLibrary
    COMMAND $<TARGET_FILE:functional_teardown_tests> HeadlessHostSmokeTest
        test_gameReachesDiscordOverGmcpWithNoMainWindow
        test_aSecondPoolLeavesNoDiscordDataBehind
        test_aSecondPoolForgetsDiscordDataAfterEveryExitEvent
        test_deleteHostForgetsDiscordDataOfAProfileReopenedUnderItsExitHandler
        test_aSecondPoolForgetsDiscordDataOfAProfileReopenedUnderItsExitHandler
        test_aProfileBroughtForwardStartsItsDiscordPresenceWithNoMainWindow)
list(APPEND allFunctionalTestNames HeadlessHostSmokeTestWithDiscordLibrary)
# HeadlessHostSmokeTest runs with no Mudlet.ini, so its tests see the defaults. Its Mudlet.ini case runs
# again in a process of its own, where one is written before anything reads it: the trigger match pool
# reads it once, and no other test there runs on its values.
add_test(NAME HeadlessHostSmokeTestWithMudletIni
    COMMAND $<TARGET_FILE:functional_teardown_tests> HeadlessHostSmokeTest
        test_profileWithNoMainWindowTakesItsSettingsFromMudletIni)
list(APPEND allFunctionalTestNames HeadlessHostSmokeTestWithMudletIni)
# Qt sizes dock sides from their hints until a dock is first resized, and no window goes back to that. Mudlet making
# room for a user window by resizing its side is the switch only a test starting from the hints can see.
add_test(NAME ProfileSwitchMiniconsoleTestFromDockHints
    COMMAND $<TARGET_FILE:functional_window_tests> ProfileSwitchMiniconsoleTest
        test_aUserWindowDockedBelowTheFrontMapDockReachesAHiddenProfile)
list(APPEND allFunctionalTestNames ProfileSwitchMiniconsoleTestFromDockHints)
# The block element fills again at 125%, where the edges between a block's parts fall between device pixels
add_test(NAME GlyphOverflowTestAt125Percent
    COMMAND $<TARGET_FILE:functional_window_tests> GlyphOverflowTest test_blockElementsFillExactlyTheirPartOfTheCell)
list(APPEND allFunctionalTestNames GlyphOverflowTestAt125Percent)
# The headless blocking calls run again on Qt's own Unix event dispatcher, which, as Windows' and macOS' do, sleeps
# once it has sent what was posted, where glib's returns: an answer given from a posted event must still end the wait
if(USE_HEADLESS AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME HeadlessSessionTestWithUnixDispatcher
        COMMAND $<TARGET_FILE:functional_teardown_tests> HeadlessSessionTest test_aFirstLoadInstallsTheDefaultPackages)
    add_test(NAME HeadlessRunnerTestWithUnixDispatcher
        COMMAND $<TARGET_FILE:functional_teardown_tests> HeadlessRunnerTest test_linesPastTheBoundAreTypedInOrder)
    list(APPEND allFunctionalTestNames HeadlessSessionTestWithUnixDispatcher HeadlessRunnerTestWithUnixDispatcher)
endif()
add_grouped_test_binary(functional_media_tests ${MEDIA_GROUP_TEST_SOURCES})

# On macOS the app reads its dictionaries from the bundle's Resources folder,
# which a test binary only has if it is put next to it by hand
if(APPLE)
    file(COPY ${CMAKE_SOURCE_DIR}/src/en_US.dic ${CMAKE_SOURCE_DIR}/src/en_US.aff
         DESTINATION ${CMAKE_CURRENT_BINARY_DIR}/../Resources)
endif()

# A stand-in libvosk, so SpeechRecognizerContractTest and SpeechBridgeLuaTest can
# reach the code below VoskRecognizer's library guard on a machine with no speech
# engine - which is every CI runner. Named exactly as the real library is on each platform,
# because VoskRecognizer looks it up by filename along librarySearchPaths().
# The test copies it into its own redirected config dir, the first of those
# paths, so nothing outside the test's temporary directory is touched.
#
# Deliberately not linked into anything: it is dlopen()ed by path, which is the
# whole point, and linking it would put a second set of these symbols in the
# test binary.
add_library(vosk_stub SHARED stubs/vosk_stub.cpp)
set_target_properties(vosk_stub PROPERTIES
    PREFIX ""
    OUTPUT_NAME "libvosk"
    # No "lib" prefix from CMake and no version decoration: the name has to be
    # the one the real release ships, which VoskRecognizer hardcodes.
    # A subdirectory, NOT beside the test executables. loadVoskLibrary() asks for
    # the bare name "vosk" before it tries any search path, and the dynamic
    # loader answers that from the executable's own directory - so a stub built
    # next to the binaries is found by every test in it, from process start,
    # whether or not the test installed one - which decides the answer for every
    # case in that binary before any of them runs.
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/vosk-stub"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/vosk-stub"
    # The stub's entry points are plain extern "C" with no __declspec(dllexport),
    # so without this a Windows build produces a DLL that loads and resolves
    # nothing - QLibrary::resolve() returns null for every symbol, and a test
    # would fail for a reason that has nothing to do with what it is checking.
    WINDOWS_EXPORT_ALL_SYMBOLS ON)
if(APPLE)
    set_target_properties(vosk_stub PROPERTIES SUFFIX ".dylib")
elseif(WIN32)
    set_target_properties(vosk_stub PROPERTIES SUFFIX ".dll")
else()
    set_target_properties(vosk_stub PROPERTIES SUFFIX ".so")
endif()
# Both groups: SpeechAcrossProfilesTest builds a recognizer with it, and
# SpeechRecognizerContractTest needs it to get below the library guard at all -
# without it that binary's one case reaching live model handles skipped on every
# runner, which is the same as not having it.
add_dependencies(functional_window_tests vosk_stub)
add_dependencies(functional_media_tests vosk_stub)
# Passed rather than reconstructed in the test: the suffix rules above are the
# only place the platform naming is decided, and a test guessing at it would
# silently skip instead of failing when they change.
# Only on the files that read it, so the rest of both groups' objects stay
# free of build-tree paths and ccache can share them between worktrees.
set_property(SOURCE SpeechAcrossProfilesTest.cpp SpeechBridgeLuaTest.cpp SpeechRecognizerContractTest.cpp
    APPEND PROPERTY COMPILE_DEFINITIONS MUDLET_VOSK_STUB_LIBRARY="$<TARGET_FILE:vosk_stub>")

# AppStartupTeardownTest and HeadlessVersionTest run the shipped application
# instead of linking it, so they need that binary's path and need it built by the
# time ctest runs. Naming the target literally is deliberate: EXE_MUDLET_TARGET is
# a plain variable local to src/CMakeLists.txt, so a rename there fails generation
# here rather than quietly depending on nothing.
add_dependencies(functional_teardown_tests mudlet_executable)
set_property(SOURCE AppStartupTeardownTest.cpp HeadlessVersionTest.cpp
    APPEND PROPERTY COMPILE_DEFINITIONS MUDLET_APP_BINARY="$<TARGET_FILE:mudlet_executable>")
# The same for HeadlessRunnerTest and the mudlet-headless runner, and HeadlessSessionTest links the
# library the runner is built on
if(USE_HEADLESS)
    target_link_libraries(functional_teardown_tests PRIVATE mudlet_headless)
    add_dependencies(functional_teardown_tests mudlet_headless_executable)
    set_property(SOURCE HeadlessRunnerTest.cpp
        APPEND PROPERTY COMPILE_DEFINITIONS MUDLET_HEADLESS_BINARY="$<TARGET_FILE:mudlet_headless_executable>")
endif()

# Every list's cases, so a grouped test's properties are the solo ones verbatim
foreach(test_name ${allFunctionalTestNames})
    if(leakCheckAvailable AND NOT test_name IN_LIST leakCheckExcludedTests)
        # intercept_tls_get_addr=0 is what stops the tracer crash of #9809, at
        # the cost of not scanning dynamic TLS blocks for roots. Up to GCC 13 and
        # LLVM 16, the sanitizer runtime's __tls_get_addr interceptor - not
        # LeakSanitizer itself, which is why this is an ASAN_OPTIONS flag -
        # decides such a block carries a pre-2.25 glibc header when
        # `tls_beg % 4096` equals sizeof(Glibc_2_19_tls_header), 16 on 64-bit,
        # and reads the two words before it as the block's address and length.
        # Since glibc 2.25 there is no header there and a malloc'd block lands on
        # that offset by coincidence - roughly 1 in 256, always for the
        # mmap-backed ones - so the range recorded is garbage and the tracer dies
        # scanning it. That coincidence is why #9809 reads as a flake.
        # google/sanitizers#1322; GCC 14 and LLVM 17 replaced the guess with an
        # allocator lookup, so all four copies of this flag - here, the two
        # build-mudlet workflows, and src/LsanHooks.cpp - can go once the legs
        # that need them build with one of those.
        set(leakCheck "detect_leaks=1:intercept_tls_get_addr=0")
        # Kept as insurance rather than for a crash we still expect: if the flag
        # above ever proves incomplete, the tracer prints the stack and TLS range
        # of each thread as it reaches one, so the last line before a crash names
        # the range it died scanning - the one thing the crash line alone does
        # not say (#9809). Seven lines a run, and only on a failing test, since
        # ctest hides the output of one that passes.
        set(leakLog "LSAN_OPTIONS=log_threads=1;")
    else()
        set(leakCheck "detect_leaks=0")
        set(leakLog "")
    endif()
    # MUDLET_TEST_MODE is the variable the code already keys "don't touch the real
    # machine" off - the keychain, the update check and the real speech engine all
    # consult it. What it changes for a functional test specifically is smaller: mpkg
    # stays out of the profiles they build (see HostManager::defaultPackages() in
    # src/HostManager.cpp), and waitForEvent()/pumpEvents() become callable from Lua.
    # Set here rather than in the workflows, which only ever set it for the Lua steps,
    # so ctest behaves the same locally and in CI. A test that needs it unset has to
    # unset it itself - nothing here checks that, so see DefaultPackagesTest, which
    # asserts the variable arrives at all.
    #
    # Qt adds the xdg-desktop-portal platform theme when it believes it is running
    # sandboxed, which it decides from $SNAP, and that theme - not the application -
    # then owns the colour scheme, so setColorScheme() stops having any effect. A
    # cmake installed as a snap exports $SNAP to every test it runs, which makes
    # Mudlet look sandboxed when it is an ordinary build-tree binary, so drop it.
    set_tests_properties(${test_name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;MUDLET_TEST_MODE=1;${leakLog}ASAN_OPTIONS=${leakCheck}"
        ENVIRONMENT_MODIFICATION "SNAP=unset:"
        LABELS "functional"
        TIMEOUT 60  # seconds
    )
endforeach()

# Offscreen has no GL context, so this skips; listed as not run rather than as passed
if(TEST LabelTextureCacheTest)
    set_tests_properties(LabelTextureCacheTest PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP   : LabelTextureCacheTest::initTestCase")
endif()

# Offscreen's own screen is 800px wide, narrower than the settings dialog at its widest, and a
# language that lengthens the sidebar's names widens the dialog only as far as its screen allows.
# The path is relative because Qt splits the platform's arguments at every colon, a drive letter's too.
# A detached window has to fit on it for its right and bottom edges to be checked too.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/offscreen-wide-screen.json" "{\"screens\": [{\"name\": \"OffscreenWide\", \"x\": 0, \"y\": 0, \"width\": 1920, \"height\": 1200}]}\n")
foreach(wideScreenTest SettingsShellNavigationTest DetachedWindowPlacementTest)
    if(TEST ${wideScreenTest})
        set_tests_properties(${wideScreenTest} PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
        set_property(TEST ${wideScreenTest} APPEND PROPERTY ENVIRONMENT_MODIFICATION "QT_QPA_PLATFORM=set:offscreen:configfile=offscreen-wide-screen.json")
    endif()
endforeach()

# A buffer's default font gives the same row count for its pane's stale and laid-out
# heights at 96 DPI; 72 DPI tells them apart
set_property(TEST WindowStateGettersTest APPEND PROPERTY ENVIRONMENT "QT_FONT_DPI=72")
set_property(TEST GlyphOverflowTestAt125Percent APPEND PROPERTY ENVIRONMENT "QT_SCALE_FACTOR=1.25")

# ResetProfileTest creates a full profile per test method, so it needs a longer
# timeout than the default 60s
set_tests_properties(ResetProfileTest PROPERTIES TIMEOUT 300)
# Waits out each dock layout and tab switch, close to 40s on a fast machine
set_tests_properties(ProfileSwitchMiniconsoleTest PROPERTIES TIMEOUT 300)

# ActionBarPlacementTest takes 36 to 60s on the macOS arm64 CI runners, around the default 60s
set_tests_properties(ActionBarPlacementTest PROPERTIES TIMEOUT 300)

# DocumentMarksTest starts a profile for each case: 46s locally, and past the default 60s on the macOS arm64 CI runners
set_tests_properties(DocumentMarksTest PROPERTIES TIMEOUT 300)

# DocumentSectionsTest starts a profile for each of about a hundred cases: over the default 60s locally
set_tests_properties(DocumentSectionsTest PROPERTIES TIMEOUT 300)

# DetachedWindowOwnershipTest detaches and reattaches a window in each of its thirty cases: a median of
# 26s on the macOS arm64 runners, up to 58s, and a runner going at half speed runs out of the default 60s
set_tests_properties(DetachedWindowOwnershipTest PROPERTIES TIMEOUT 300)

# NawsWidthReportTest ran out of the default 60s on a Windows CI runner with every case so far passing
set_tests_properties(NawsWidthReportTest PROPERTIES TIMEOUT 300)

# The document view's tests start a profile in each of their cases and ran 22 to 60s on the macOS arm64 CI runners
set_tests_properties(DocumentPanesTest PROPERTIES TIMEOUT 300)
set_tests_properties(ParagraphLayoutTest PROPERTIES TIMEOUT 300)
set_tests_properties(DocumentSelectionTest PROPERTIES TIMEOUT 300)
set_tests_properties(DocumentTableViewTest PROPERTIES TIMEOUT 300)
set_tests_properties(DocumentCaretTest PROPERTIES TIMEOUT 300)
set_tests_properties(MainWindowViewTest PROPERTIES TIMEOUT 300)

# AppStartupTeardownTest starts the application eight times over, as far as
# forwarding a link, and a sanitiser build spends seconds on each of those start-ups
set_tests_properties(AppStartupTeardownTest PROPERTIES TIMEOUT 300)

# HeadlessVersionTest runs the application once per row of its matrix, for the
# same reason
set_tests_properties(HeadlessVersionTest PROPERTIES TIMEOUT 300)
if(TEST HeadlessRunnerTest)
    set_tests_properties(HeadlessRunnerTest PROPERTIES TIMEOUT 300)
endif()

# HeadlessSessionInputTest starts a fresh headless profile in each of its cases, as HeadlessSessionTest does
if(TEST HeadlessSessionInputTest)
    set_tests_properties(HeadlessSessionInputTest PROPERTIES TIMEOUT 300)
endif()

# HeadlessSessionCommandsTest starts a fresh headless profile in each of its cases too
if(TEST HeadlessSessionCommandsTest)
    set_tests_properties(HeadlessSessionCommandsTest PROPERTIES TIMEOUT 300)
endif()

# HeadlessSessionTest starts a fresh headless profile in nearly every one of its
# cases, so it needs a longer timeout than the default 60s
if(TEST HeadlessSessionTest)
    set_tests_properties(HeadlessSessionTest PROPERTIES TIMEOUT 300)
endif()
foreach(test_name HeadlessSessionTestWithUnixDispatcher HeadlessRunnerTestWithUnixDispatcher)
    if(TEST ${test_name})
        set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT "QT_NO_GLIB=1")
    endif()
endforeach()
if(TEST HeadlessSessionMapTest)
    set_tests_properties(HeadlessSessionMapTest PROPERTIES TIMEOUT 300)
endif()
if(TEST HeadlessSessionCompletionTest)
    set_tests_properties(HeadlessSessionCompletionTest PROPERTIES TIMEOUT 300)
endif()
if(TEST HeadlessSessionOutputTest)
    set_tests_properties(HeadlessSessionOutputTest PROPERTIES TIMEOUT 300)
endif()
if(TEST HeadlessSessionAreaTest)
    set_tests_properties(HeadlessSessionAreaTest PROPERTIES TIMEOUT 300)
endif()
if(TEST HeadlessSessionLinksTest)
    set_tests_properties(HeadlessSessionLinksTest PROPERTIES TIMEOUT 300)
endif()
if(TEST HeadlessSessionWindowsTest)
    set_tests_properties(HeadlessSessionWindowsTest PROPERTIES TIMEOUT 300)
endif()
if(TEST HeadlessSessionWindowTextTest)
    set_tests_properties(HeadlessSessionWindowTextTest PROPERTIES TIMEOUT 300)
endif()

# Undo/redo tests need a longer timeout due to large batch operations
set_tests_properties(dlgTriggerEditorUndoRedoTest PROPERTIES TIMEOUT 300)

# MultilineTriggerReentrancyTest creates a fresh profile per test method, so it needs a longer timeout
set_tests_properties(MultilineTriggerReentrancyTest PROPERTIES TIMEOUT 300)

# GMCPCharLoginTest creates a fresh profile per test method, so it needs a longer timeout
set_tests_properties(GMCPCharLoginTest PROPERTIES TIMEOUT 600)

# DebugConsoleFilterTest boots a fresh profile for most of its methods, and timed out against
# the default 60s on the macOS x86_64 runner, where it measured 46.95s when it passed. Waiting on
# the connection dialog instead of sleeping through it took the Linux run from 30s to 9s, so this
# is headroom rather than a necessity now, and it is what the other per-method-profile tests use.
set_tests_properties(DebugConsoleFilterTest PROPERTIES TIMEOUT 300)

# TelnetReconnectStateTest creates a fresh profile per test method and reconnects it several
# times per method, so it needs a longer timeout
set_tests_properties(TelnetReconnectStateTest PROPERTIES TIMEOUT 300)

# MsdpMalformedDiagnosticTest creates a fresh profile per test method, so it needs a longer timeout
set_tests_properties(MsdpMalformedDiagnosticTest PROPERTIES TIMEOUT 300)

# TelnetLargeBurstTest boots a full profile and then waits out a 780 KB burst,
# both of which sanitiser builds stretch well past the default budget, and a
# loaded macOS runner took it to 282s
set_tests_properties(TelnetLargeBurstTest PROPERTIES TIMEOUT 600)

# TelnetLatePasswordTest boots a Mudlet and a profile for each of its cases and waits out the
# auto-login timers in real time, which takes half the default budget without sanitisers and
# more than all of it with them
set_tests_properties(TelnetLatePasswordTest PROPERTIES TIMEOUT 300)

# TelnetLatencyMeasurementTest boots a full profile and then spends its runtime in
# real time by design - every round trip it times, and every stall it places, has
# to be waited out - so it needs a longer timeout
set_tests_properties(TelnetLatencyMeasurementTest PROPERTIES TIMEOUT 300)

# TelnetConnectFailureTest creates a fresh profile per test method and waits out a connection
# attempt that is refused and then retried, so it needs a longer timeout
set_tests_properties(TelnetConnectFailureTest PROPERTIES TIMEOUT 300)

# TelnetConnectLookupRaceTest creates a fresh profile per test method and waits out a connect to
# an address nothing answers on, so it needs a longer timeout
set_tests_properties(TelnetConnectLookupRaceTest PROPERTIES TIMEOUT 300)

# GlyphOverflowTest creates a fresh profile per test method and sweeps two font
# families across 22 sizes, so it needs a longer timeout
set_tests_properties(GlyphOverflowTest PROPERTIES TIMEOUT 600)

# TelnetCharsetNegotiationTest creates a fresh profile per test case, each of which
# also reconnects, so it needs a longer timeout
set_tests_properties(TelnetCharsetNegotiationTest PROPERTIES TIMEOUT 300)

# TelnetNewEnvironTest, TelnetOptionsReportTest, TelnetAtcpMspTest,
# TelnetPasswordMaskTimeoutTest and TelnetClientNameTest each boot a full profile,
# which is nearly all of their runtime and the part a sanitizer and a loaded runner
# stretch, so they get the same headroom as their neighbours
set_tests_properties(TelnetNewEnvironTest TelnetOptionsReportTest TelnetAtcpMspTest TelnetPasswordMaskTimeoutTest TelnetClientNameTest PROPERTIES TIMEOUT 300)

# ProfileLifecycleTest opens and closes several profiles, and every open is a
# full profile load and every close a full save, so it needs a longer timeout
set_tests_properties(ProfileLifecycleTest PROPERTIES TIMEOUT 300)

# MissingDisplayFontTest opens, reopens and closes profiles across some fifty cases;
# a macOS runner takes 45s of the default 60s, and a busy one ran out
set_tests_properties(MissingDisplayFontTest PROPERTIES TIMEOUT 300)

# FeedChecksumRaceTest passes in about 5 seconds, so this timeout is only ever
# reached by a run that is already failing - and that run has to be allowed to
# finish, because the assertion message is the whole point of the file. Its
# nominal budget looks like ~120s of QTRY timeouts, but QTRY waits three times
# what it is told: once to poll, then twice more to build the "would have passed
# after N ms" debug message. Measured at 263s with every wire cut, and the six
# cases added since each stop at their first blocking wait for at most 280s
# more, so anything below that turns a readable failure into a silent ctest
# kill. Guarded, because without the updater the test does not exist and
# naming a test that does not exist is a hard CMake error
if(USE_UPDATER)
    set_tests_properties(FeedChecksumRaceTest PROPERTIES TIMEOUT 600)
endif()

# TMediaLoopTest probes the audio backend and creates a fresh profile per test method,
# and each clip has to be waited out in real time, so it needs a longer timeout.
# VideoOutputHideTest boots one profile for the whole class and waits two of its three endings
# out in real time, and takes the same headroom.
# No test binary runs src/main.cpp, so pin QT_MEDIA_BACKEND for both, and for HeadlessMediaDebugTest, TAudioMixerTest and TMediaPanTest,
# to what main.cpp picks for the shipped application - otherwise the tests silently exercise Qt's default backend for
# the platform rather than the one users actually get. It is empty, and so a no-op, on Linux.
if(APPLE OR WIN32)
    set(mediaLoopTestBackend "ffmpeg")
else()
    set(mediaLoopTestBackend "")
endif()
set_tests_properties(TMediaLoopTest VideoOutputHideTest TAudioMixerTest TMediaPanTest PROPERTIES TIMEOUT 300)
if(mediaLoopTestBackend)
    # APPEND, so the environment set by the loop above stays in force rather than being replaced
    set_property(TEST TMediaLoopTest VideoOutputHideTest HeadlessMediaDebugTest TAudioMixerTest TMediaPanTest APPEND PROPERTY ENVIRONMENT "QT_MEDIA_BACKEND=${mediaLoopTestBackend}")
endif()

# StarterUiSectionsTest creates a fresh profile per test method and one of them
# waits out the delay before the interface comes back on duty, so it needs a
# longer timeout
set_tests_properties(StarterUiSectionsTest PROPERTIES TIMEOUT 300)

# The round-trip tests boot a full mudlet instance and save/reload profile and
# map data, so they need a longer timeout
set_tests_properties(ProfileRoundTripTest MapRoundTripTest MapProgressDialogSeamTest MapCloseDuringImportTest PROPERTIES TIMEOUT 300)

# MapAreaReassignmentTest reports a cost curve built from thousands of rooms,
# which takes minutes rather than milliseconds if the quadratic term returns
set_tests_properties(MapAreaReassignmentTest PROPERTIES TIMEOUT 300)

# The settings tests build the whole preferences dialog once per test method,
# and several of them wait out a quiet window to prove no apply happened
set_tests_properties(SettingsBannerTest
                     SettingsDeepLinkTest
                     SettingsDirtyApplyTest
                     SettingsHostLifecycleTest
                     SettingsInputLineFontNoticeTest
                     SettingsInstantApplyTest
                     SettingsLiveSyncTest
                     SettingsMapControlsTest
                     SettingsPageFlowTest
                     SettingsRoundTripTest
                     SettingsSearchTest
                     SettingsShellNavigationTest
                     PROPERTIES TIMEOUT 300)
# SettingsAppearanceTest takes ~200s on the macOS runner and hit 300s on a loaded one
set_tests_properties(SettingsAppearanceTest PROPERTIES TIMEOUT 600)

# SidebarToggleTest restyles the whole application several times in one case, which a
# loaded macOS runner can stretch past the 60s default though it takes seconds when idle
set_tests_properties(SidebarToggleTest PROPERTIES TIMEOUT 300)

# PackageRepositoryDownloadTest passes in seconds, so this timeout is only ever
# reached by a run that is already failing - and each of its QTRY assertions has
# to be allowed to run out, 15s apiece, before it can say what went wrong. That
# adds up to a couple of minutes across the cases, so a shorter timeout would
# turn a readable failure into a silent ctest kill
set_tests_properties(PackageRepositoryDownloadTest PROPERTIES TIMEOUT 300)

# PackageExporterDialogTest creates a fresh profile per test method and several of
# its methods export and then install a package, so it needs a longer timeout
set_tests_properties(PackageExporterDialogTest PROPERTIES TIMEOUT 300)

# HostWidgetDecouplingTest creates a fresh profile per test method, so it needs a longer timeout
set_tests_properties(HostWidgetDecouplingTest PROPERTIES TIMEOUT 300)

# ConsoleModelExtractionTest creates a fresh profile per test method, so it needs a longer timeout
set_tests_properties(ConsoleModelExtractionTest PROPERTIES TIMEOUT 600)

# The macOS runner runs ctest at twice its 3 cores beside the Lua suite, which takes
# these from a 19-35s median there to the 60s default or near it
set_tests_properties(ReadabilityAuditTest EditorChromeTest TextZoomTest PROPERTIES TIMEOUT 300)
if(USE_3DMAPPER)
    set_tests_properties(ModernMapperSceneTest Map3DViewEditingTest Map3DViewInteractionTest PROPERTIES TIMEOUT 300)
endif()

# ConnectionDialogOpenProfileTest waits out a real reconnect (15s budget) on top
# of two profile loads and a full mudlet start under ASan, so the 60s default is
# too tight for a loaded machine even though the file runs in ~2s
set_tests_properties(ConnectionDialogOpenProfileTest PROPERTIES TIMEOUT 300)

# ConnectionDialogCrashTest waits out two real profile copies (15s budget each)
# on top of a full mudlet start under ASan, so the 60s default is too tight for
# a loaded machine even though the file runs in ~2s
set_tests_properties(ConnectionDialogCrashTest PROPERTIES TIMEOUT 300)

# FrontendRefreshSeamTest creates a fresh profile per test method, and one of them waits out the
# post-load tab indicator refresh before it can prove anything, so it needs a longer timeout
set_tests_properties(FrontendRefreshSeamTest PROPERTIES TIMEOUT 300)

# HyperlinkModelSplitTest creates a fresh profile per test method, and one of
# them waits out a deliberately long OSC 8 reveal delay, so it needs a longer timeout
set_tests_properties(HyperlinkModelSplitTest PROPERTIES TIMEOUT 300)

# ConsoleSearchBarTest creates a fresh profile per test method, so it needs a longer timeout
set_tests_properties(ConsoleSearchBarTest PROPERTIES TIMEOUT 300)

# NarrowWindowWrapTest creates a fresh profile per test method, so it needs a longer timeout
set_tests_properties(NarrowWindowWrapTest PROPERTIES TIMEOUT 300)

# NotepadTest creates a fresh profile per test method, so it needs a longer timeout
set_tests_properties(NotepadTest PROPERTIES TIMEOUT 300)

# WrapLineRewrapTest creates a fresh profile per test method, so it needs a longer timeout
set_tests_properties(WrapLineRewrapTest PROPERTIES TIMEOUT 300)

# ScrollLostOnPartialRepaintTest creates a fresh profile per test method, so it needs a longer timeout
set_tests_properties(ScrollLostOnPartialRepaintTest PROPERTIES TIMEOUT 300)

# TelnetStringSequenceRecoveryTest runs its introducer matrix over a real
# socket, waiting out cTelnet's 300ms idle flush in several cases and
# reconnecting in others, so it needs a longer timeout
set_tests_properties(TelnetStringSequenceRecoveryTest PROPERTIES TIMEOUT 300)

# CopyAsImageTest, MainConsoleSelectionTest and OpaqueConsolePaintTest create a fresh profile per test method, so they need a longer timeout
set_tests_properties(CopyAsImageTest OpaqueConsolePaintTest PROPERTIES TIMEOUT 300)
# A loaded macOS runner took MainConsoleSelectionTest to 287s
set_tests_properties(MainConsoleSelectionTest PROPERTIES TIMEOUT 600)

# TDiscordModeTest drives the real discord-rpc library end-to-end. The library's
# reconnect backoff is a process-global (60s ceiling) that the suite's
# init/shutdown churn can inflate, so a fresh handshake can take a while (see
# establishDiscordLogin in TDiscordModeTest.cpp). 300s covers up to three such
# waits - the warm-up plus a per-test fallback in each end-to-end test, ~195s
# worst case - well beyond the default 60s.
set_tests_properties(TDiscordModeTest PROPERTIES TIMEOUT 300)

# Let TDiscordModeTest find the bundled discord-rpc library so the Lua API
# permission gating tests can run (they skip when it is unavailable), and
# HeadlessHostSmokeTestWithDiscordLibrary drive Discord with it and no main window
if(WIN32)
    set(DISCORD_RPC_PATH_VARIABLE "PATH")
elseif(APPLE)
    set(DISCORD_RPC_PATH_VARIABLE "DYLD_LIBRARY_PATH")
else()
    set(DISCORD_RPC_PATH_VARIABLE "LD_LIBRARY_PATH")
endif()
set_property(TEST TDiscordModeTest HeadlessHostSmokeTestWithDiscordLibrary APPEND PROPERTY
    ENVIRONMENT_MODIFICATION "${DISCORD_RPC_PATH_VARIABLE}=path_list_prepend:${CMAKE_SOURCE_DIR}/3rdparty/discord/rpc/lib")
# Each says which way it runs: the one with the library is skipped where it cannot
# load, and the one without warns where a library is found anyway
set_property(TEST HeadlessHostSmokeTest APPEND PROPERTY ENVIRONMENT "MUDLET_TEST_DISCORD_LIBRARY=absent")
set_property(TEST HeadlessHostSmokeTestWithDiscordLibrary APPEND PROPERTY ENVIRONMENT "MUDLET_TEST_DISCORD_LIBRARY=present")
set_tests_properties(HeadlessHostSmokeTestWithDiscordLibrary PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP   : HeadlessHostSmokeTest::initTestCase")
set_property(TEST HeadlessHostSmokeTestWithMudletIni APPEND PROPERTY ENVIRONMENT "MUDLET_TEST_MUDLET_INI=present")
# The environment outranks Mudlet.ini for the trigger match pool, and the pool is what only this run can check
set_property(TEST HeadlessHostSmokeTestWithMudletIni APPEND PROPERTY
    ENVIRONMENT_MODIFICATION "MUDLET_MATCH_THREADS=unset:" "MUDLET_MATCH_THRESHOLD=unset:")
set_tests_properties(HeadlessHostSmokeTestWithMudletIni PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP   : HeadlessHostSmokeTest::initTestCase")
# Report-only: what a Lua enableTrigger()/disableTrigger() call costs on a large
# trigger tree with the script editor closed and open. Never registered with
# ctest; run it directly and read the METRIC lines.
add_functional_test_binary(TriggerToggleEditorBenchmark TriggerToggleEditorBenchmark.cpp)
