# Test deletion audit

Date: 2026-12-07. Baseline commit: `8bba8d4`.

## Result

Deleted **51 of 93 test methods**, plus their unused mock classes and the settings screenshot harness. **42 remain**, with the original bodies unchanged. No production code was changed and no replacement tests were written.

| Measure | Before | After |
| --- | ---: | ---: |
| Test methods (excluding fixtures and data providers) | 93 | 42 |
| Methods enabled in the default run | 84 | 37 |
| Opt-in window-lifecycle methods | 9 | 5 |
| CTest executables | 6 | 6 |
| Median wall-clock runtime | 17.95 s | 8.82 s |

Runtime reduction: **50.9%**. Method-count reduction: **54.8%**. Parameterized rows are not counted as separate methods.

## Measurement

Same checkout, machine, Qt 6.10.2 MSVC Release build, and default CTest environment. Sequential execution; window-lifecycle opt-in disabled both before and after. Builds, compilation, and packaging are excluded. All six CTest executables passed in each of the six valid measured runs.

- Before: 18.99, 17.95, 17.41 seconds.
- After: 9.29, 8.82, 8.70 seconds.
- An extra baseline run overlapped removal of its QML fixture. It failed and is excluded, not treated as a speed improvement. The fixture was restored for the replacement baseline run and deleted afterward.
- Logs: `build/webengine-fixed-qt6102/test-audit-before.log`, `test-audit-before-2.log`, `test-audit-before-3-valid.log`, and `test-audit-after-{1,2,3}.log`.

Command (Qt bin directory on PATH):

```powershell
C:/Qt/Tools/CMake_64/bin/ctest.exe --test-dir build/webengine-fixed-qt6102 -C Release --output-on-failure
```

The five tests marked **opt-in** below were not executed. They still compile; this audit does not claim their real-window behavior was verified.

## Deletion policy

Removed whole tests dominated by screenshots/pixel styling, UI text or widget structure, fake-backend call counting, trivial mappings/default getters, or duplicate window paths. Mixed screenshot/behavior tests were deleted whole rather than rewritten, including the broad tab UI test. Consequently this intentionally removes drag/reorder visual coverage, not merely image-file output.

Removed the unused `FakeWindowBackend`, `SettingsState`, `SettingsHotkey`, `BrowserSink`, and `settings_harness.qml`, plus their dead build wiring. Existing generated screenshot files and unrelated review/build directories were not deleted.

Retained asynchronous tests sometimes count real emitted signals or completion callbacks to establish timeout, cancellation, or lifetime outcomes. They do not merely assert a mocked collaborator was called. Network tests substitute only the network transport and exercise the real loader/update checker, timers, and model state.

## Specific bug caught by every retained test

### app_window_tests.cpp

| Test | Specific bug it catches |
| --- | --- |
| `optionalInventoryShortcutStartsUnassignedAndPreservesSavedChoice` | An unassigned inventory shortcut is silently registered, or a saved/cleared shortcut is lost after reconstruction. |
| `nativeShortcutIsQueuedAndCannotReenterDuringBrowserStartup` | Repeated WM_HOTKEY events re-enter Chromium startup through a nested event loop instead of coalescing into one activation. |
| `queuedShortcutRespectsSuspensionAndObjectLifetime` | An already queued hotkey fires after capture suspension or after the hotkey object has been destroyed. |
| `settingsAndEditorSuspensionsHaveIndependentOwnership` | Closing Settings re-registers a global hotkey while its shortcut editor still owns a suspension. |

### anti_champion_tests.cpp

| Test | Specific bug it catches |
| --- | --- |
| `schemaDistinguishesNullFromMissing` | A valid null/unknown anti-champion result is treated as an old cache schema, causing unnecessary refetches. |
| `breakerFilterSupportsKnownTypesAndOrQueries` | Short -b prefixes fail to select the right champion type, or multiple filters are combined as AND instead of OR. |
| `breakerTypeDoesNotAffectWeaponOrder` | Champion type starts changing season/name ordering in normal, all-weapons, name-search, or breaker-filter results. |

### browser_process_tests.cpp

| Test | Specific bug it catches |
| --- | --- |
| `preparationFailureClearsWaitingWithoutOpeningWindows` | Failed browser preparation leaves the getting-ready state active or its helper process alive. |
| `userRequestShowsPreparingStateAndReadyClearsItWithoutOpening` | Repeated requests during warm-up leave the preparation indicator stuck after the helper becomes ready. |
| `shutdownClearsPreparingStateBeforeChromiumIsReady` | Shutting down during startup leaves isPreparingForUser latched true. |
| `warmUpDoesNotBlockLauncherOrShowWindows` | Chromium warm-up blocks the launcher event loop, exposes a window, or starts another helper on repeated warm-up. |

### network_failure_tests.cpp

| Test | Specific bug it catches |
| --- | --- |
| `updateTimeoutAndRecovery` | A stalled update request never times out, competing checks overlap, or retry cannot recover after cancellation. |
| `malformedUpdate` | HTML, an empty object, or an invalid version is accepted as a successful update response or leaves checking latched. |
| `refreshKeepsLastData` | Timeout/offline/malformed refresh discards the last usable weapon list or query, or prevents a subsequent successful refresh. |
| `oldSchemaRefreshIsBounded` | Repeated old-schema responses cause an unbounded refetch loop or replace usable cached data. |
| `bootFailureStillReportsAndCompletesCallback` | Invalid initial weapon data fails without completing the startup callback, leaving boot waiting indefinitely. |
| `supersededReplyDoesNotDisableWatchdog` | Cancelling a superseded request disables the active request's timeout or completes the obsolete callback. |

### embedded_browser_tests.cpp

| Test | Specific bug it catches |
| --- | --- |
| `weaponTabsReuseHashIgnoringUrlDetails` | Different slugs, rolls, or query strings create duplicate tabs for one weapon hash instead of reusing its existing view. |
| `pageColorIsReadOnlyForGodrollAndTracksTheme` | An external origin supplies tab theme color, theme changes are ignored, or transparent body color loses the root fallback. |
| `inventoryNavigationStaysPinned` | Link clicks, history.pushState, or document navigation replace My Inventory instead of opening another tab; inventory filters must remain local. |
| `warmupPageIsNotInBrowserHistory` | Back navigation returns to the empty warm-up page instead of stopping at the first real page. |
| `restoredBoundsRemainInsideAnAvailableScreen` | An entirely off-screen saved window remains unreachable, or a partly visible window is unnecessarily moved. |
| `headerlessWorksWithBothWindowStyles` | Changing header/window styles leaves a headerless window unmovable off-screen or leaves native windows in Tool mode. |
| `independentMarginsRespectMinimumWindowSize` | Large margins shrink the window below 500x500, couple independent axes, or leave taskbar-sized space at zero margin. |
| `explicitCloseDismissesLauncherPreviewAcrossRecreation` | A weapon window explicitly closed by the user reappears with launcher preview after window recreation. |
| `styleRecreationKeepsProfileAndHiddenState` | Switching native/custom chrome destroys the shared browser profile or unexpectedly shows a hidden window. |
| `customTabsUseUpperMarginWithoutLeavingScreen` | The tab strip consumes a full extra upper margin instead of half its height, or small margins move it off-screen. |
| `visibilityAnimationDoesNotChangeHiddenWindowGeometry` | Delayed resize/state notifications during fading change normal geometry or prematurely stop visibility animation. |
| `firstDoubleClickRestoreUsesFallbackAndInterruptedResizeSettles` | First restore uses a tiny warm-up size, or an interrupted maximize animation never settles and leaves input disabled. |
| `normalRestoreGeometryPersistsAcrossBrowserInstances` | First restore fails to persist its fallback, or subsequent windows forget the user's normal bounds. |
| `internalNavigationOnlyAllowsGodrollAndAuthenticationRoutes` | Strict routing trusts lookalike hosts, user-info URLs, alternate ports, path traversal, or non-web schemes. |
| `externalRoutingDisabledKeepsWebRedirectsInside` | Disabling external routing still sends an HTTP redirect to the system browser rather than completing internally. |
| `externalLinksRedirectsAndPopupsLeaveHiddenPageIntact` | Strict external routing replaces the current page, displays an error, or leaks a popup after an external link/redirect. |
| `coldStartAndRepeatedOpenCloseReuseRenderer` **(opt-in)** | Repeated reopen creates new pages/profiles/renderers or reloads the page instead of retaining the existing browser session. |
| `refreshShortcutsReloadWithExpectedCachePolicyAndPreserveTyping` **(opt-in)** | Hard-reload shortcuts use normal cache policy, or typing Shift+R in an editable field reloads the page. |
| `separateWindowsShareSessionButNotNavigationOrLifetime` **(opt-in)** | Closing/destroying one browser destroys the other window's shared profile or changes its page/visibility. |
| `replacingNavigationDoesNotShowAnErrorAndShowsExternalOrigin` | Replacing an in-flight navigation leaves an error panel visible despite the new destination loading successfully. |
| `visibilityMotionReversesAndPreservesNormalBounds` **(opt-in)** | Reversing hide/show loses normal geometry, re-maximizes the window, or a stale animation reopens it after final hide. |
| `restoredWindowHasEightResizeTargetsAndNativeFrame` **(opt-in)** | Restored frameless window edges do not receive native resize hits, or resize handles intercept maximized content. |

### settings_tests.cpp

| Test | Specific bug it catches |
| --- | --- |
| `automaticGodrollDefaultsOffAndPreservesManualOverride` (added after audit) | Upgrading silently enables automatic Godroll loading, saved preferences are lost, or Shift cannot load Godroll while automatic loading is disabled. |
| `preferencesDefaultOnAndPersistIndependently` | Changing/reloading one browser preference resets independently saved native-window or external-browser preferences. |
| `browserAppearancePersistsAndClamps` | Fractional opacity is truncated on reload, values exceed supported opacity limits, or independent margins are lost. |
| `browserMarginLockPersistsAndLinksBothDirections` | Linked margins update in only one direction, remain linked after unlocking, or restore the wrong lock state. |

## Deleted methods

Post-audit regression: `tabContextMenuTargetsClickedViewAndProtectsInventory` verifies that a background tab's menu opens that tab's URL, follows reordered tabs, preserves My Inventory during bulk closes, and still allows explicitly closing My Inventory.

### embedded_browser_tests.cpp

- `browserTabsKeepInventoryFirstAndCloseIndependently`
- `tabbedBrowserWithHeaderKeepsOpaqueStripAndTopClose`
- `browserContextMenuKeepsActionsAndOpensCurrentPage`
- `maximizedBoundsFillTheAvailableWorkArea`
- `fallbackRestoreUsesTwoThirdsOfTheAvailableScreen`
- `titleBarDoubleClickDoesNotStartDragging`
- `nativeWindowBypassesCustomChrome`
- `launcherPreviewDoesNotCreateOrShowAnEmptyWindow`
- `appearanceRefreshKeepsViewAndRoundsMaximizedWindow`
- `liveResizeInterpolatesActualWindowGeometry`
- `maximizeSnapshotFadesWithoutStretching`
- `hiddenTitleBarUsesBoldPlainTextAndElidesLongTitles`
- `resizeRegionsHaveGenerousCornersAndPreserveWindowButtons`
- `hiddenWindowResizeTargetsHaveMatchingCursorsAndMasks`
- `hiddenWindowHasEightPixelCornersOnlyWhenRestored`
- `hiddenExplicitMaximizeKeepsRestoreBoundsAndSeparateAnimation`
- `hiddenMaximizeTimelineSettlesAfterReversalMoveAndMinimize`
- `snapshotCanvasPreservesImageSizeWithoutTakingFocus`
- `hiddenWindowButtonsAnimateHoverInBothDirections`
- `customTitleBarLayoutAndControls`
- `navigationKeepsBrowserVisibleWithoutLoadingScreen`
- `ownedWindowReusesViewAndRestoresMaximized`

### app_window_tests.cpp

- `externalInventoryShortcutNeverControlsExistingInAppWindow`
- `backgroundWindowIsRaisedBeforeItCanBeClosed`
- `shortcutTogglesDuringLoadingWithoutCreatingOrReloadingWindow`
- `closedWeaponReopensWithoutNavigatingToInventory`
- `hashOnlyWeaponRequestPreservesGeneratedSlugAndRoll`
- `firstUseOpensInventory`
- `repeatedPressesDuringLoadingReuseOneWindowAndRequest`
- `sameInventoryPreservesFiltersAndDoesNotReload`
- `differentPageNavigatesInSameWindow`
- `closeDuringLoadingReopensImmediately`
- `weaponsAndInventoryReuseIndependentWindows`
- `failedLoadCanBeRetriedWithoutRecreatingWindow`
- `invalidOriginsAreRejected`
- `creationFailureCanBeRetried`
- `shortcutPoliciesAndCrossActionConflicts`

### settings_tests.cpp

- `tabsStayInsidePaddedBackground`
- `browserTabsPreferencePersists`
- `customWindowSourceGateIgnoresEnvironmentOverrides`
- `existingPreferencesWithoutBrowserSettingDefaultToEnabled`
- `browserRouting`
- `switchingBrowserModesDoesNotReuseTheOtherRoute`
- `settingsSectionsAndDescriptions`
- `launcherTabsInteractionAndRendering`

### network_failure_tests.cpp

- `updateErrors`

### browser_process_tests.cpp

- `launcherFocusRequestsDoNotShowHiddenWindowsOrStartBrowser`
- `preparingVisualUsesBootArtworkAndSequentialDotsWithoutShowing`
- `invalidUrlDoesNotStartBrowser`
- `requestsDuringStartupReuseOneHelperAndRecoverAfterCrash`

### anti_champion_tests.cpp

- `presentationUsesOnlyKnownValues`
