# Kicker HiDPI panel tests

These are isolated integration/regression tests for the real Kicker, Taskbar
and MiniPager applets. They capture the private root window, read the published
X window geometry, inspect process maps, measure painted icon pixels and send
XTest clicks to the observed Taskbar/MiniPager targets. They do not use
test-only Kicker code paths.

## Dependencies

The test needs a matching experimental TQt, TDELibs and TDEBase build, plus a
private staging prefix containing `tdeinit`, Kicker's applet modules, the
Plastik widget style plugin and runtime data. Build the Twin Plastik decoration
module from the same TDEBase build (at most two jobs):

```sh
cmake --build "$TDEBASE_BUILD_ROOT" --target twin_plastik-module -j2
```

Set `TDE_HIDPI_TWIN_DECORATION_MODULE` to the resulting `twin_plastik.so`.
The runner copies it and `childpanelextension.desktop` into a per-case overlay;
it does not install into the supplied prefix or the active system. Other
required paths are passed as arguments, so the tests do not depend on a
developer's home directory or on the nightly-build directory layout.

The host needs bubblewrap with unprivileged user, mount and PID namespaces
available; the shared TQt `run-private-desktop` wrapper; Xvfb, xauth,
`dbus-run-session`, `xwininfo`, `xprop`, `xwd`, ImageMagick `convert`, Python 3,
Xtst and a C++ compiler with TQt and X11 development headers. Set
`TQT_SOURCE_ROOT` or pass the paired source/build roots so the runner can locate
the wrapper. Its `--self-test` must pass before graphical cases. Run the test
inside a disposable mount/PID namespace with private `/tmp`, `/run` and HOME;
the wrapper then creates and proves a separate Xvfb, Xauthority and D-Bus
session. If namespace creation or the wrapper self-test fails, do not run the
fixture.

## Run one case or the Custom 16 px matrix

Run graphical tests only in a disposable mount/PID namespace with isolated
`/tmp`, `/run` and HOME mounts, and bind only the selected source/build/staging
roots and output directory. Inside that namespace, invoke:

```sh
kicker/tests/run-hidpi-panel-test.sh \
  "$TQT_SOURCE_ROOT" "$TQT_BUILD_ROOT" "$TDELIBS_BUILD_ROOT" \
  "$TDEBASE_BUILD_ROOT" "$TDE_STAGE_PREFIX" "$TEST_OUTPUT" \
  1.5 horizontal custom 16 4 16 4 large
```

The final arguments are scale, orientation, size preset, Custom thickness,
desktop count, configured Taskbar icon size, fixture window count and fixture
mode. Scale accepts `disabled`, `1.0`, `1.25`, `1.5`, `1.75`, `2.0` and `optout`;
orientation accepts `horizontal` or `vertical`; size accepts `tiny`, `small`,
`normal`, `large` or `custom`. Each case refuses to overwrite old output.

To run both orientations at Custom 16 px through the complete scale matrix
(Disabled, 100%, 125%, 150%, 175%, 200% and opt-out):

```sh
kicker/tests/run-hidpi-panel-matrix.sh \
  "$TQT_SOURCE_ROOT" "$TQT_BUILD_ROOT" "$TDELIBS_BUILD_ROOT" \
  "$TDEBASE_BUILD_ROOT" "$TDE_STAGE_PREFIX" "$TEST_OUTPUT"
```

To exercise Tiny, Small, Normal and Large presets in both orientations at 100%
and 200%:

```sh
kicker/tests/run-hidpi-panel-size-matrix.sh \
  "$TQT_SOURCE_ROOT" "$TQT_BUILD_ROOT" "$TDELIBS_BUILD_ROOT" \
  "$TDEBASE_BUILD_ROOT" "$TDE_STAGE_PREFIX" "$TEST_OUTPUT"
```

To cover Custom sizes above the configured 16 px minimum and around the 22 px
XEmbed client boundary, in both orientations at 150%:

```sh
kicker/tests/run-hidpi-panel-custom-edge-matrix.sh \
  "$TQT_SOURCE_ROOT" "$TQT_BUILD_ROOT" "$TDELIBS_BUILD_ROOT" \
  "$TDEBASE_BUILD_ROOT" "$TDE_STAGE_PREFIX" "$TEST_OUTPUT"
```

This adds ten cases: 17, 21, 22 and 23 px at 150%, plus 40 px at 200%, all in
both orientations. The first eight cases use four windows to retain crowded
Taskbar interaction coverage; the two 40 px cases use one large window so its
32 px preview icon cannot be hidden behind another fixture window. The Custom
values remain literal constraints; the test asserts outer panel geometry,
painted Taskbar pixels, MiniPager preview fit/pixels and desktop change.
Custom thickness input is limited to integers from 16 through 256 px to match
the `CustomSize` KConfig minimum and avoid shell arithmetic ambiguity. A raw
15 px config was experimentally clamped to the 16 px minimum and is rejected by
the runner rather than represented as a 15 px panel.

The single-case runner can be used for other combinations. Custom matrix cases
use four windows and four desktops to verify Taskbar activation and MiniPager
selection. Preset matrix cases use one window and also verify minimization of
an already active Taskbar entry. MiniPager painting is checked against the
scaled miniature window rectangle inside each desktop cell, not just the outer
cell bounds; the 16 px Custom profile correctly omits an icon when that
miniature rectangle is too small, while the desktop cell remains clickable.
The Taskbar pixel assertion allows the frame/content inset in a constrained
vertical panel and verifies the visible painted region and click target.

The wrapper records exact TQt/TDECore/TDEUI selections and hashes, then audits
live `/proc` maps. The test additionally requires the built Kicker module,
Taskbar module, MiniPager module and private Twin decoration path in process
maps. The Python helpers and C++ client reject launch without the wrapper proof.
Artifacts are stored under the supplied output root by factor, orientation,
panel size, desktop count and fixture size.

The System Tray module is optional in the supplied stage. If
`lib/trinity/systemtray_panelapplet.so` is present, the map collector records it
and the runner requires that Kicker loaded the same canonical module path. This
prevents a missing desktop entry, `.la` file or alternate plugin path from being
mistaken for an XEmbed test.

## Current evidence and limits

The versioned Custom 16 px matrix passed 14/14 cases: both orientations at
Disabled, 100%, 125%, 150%, 175%, 200% and opt-out. Horizontal panel geometry
was 1280×17; vertical geometry was 17×800. The horizontal Taskbar icon painted
at 16×16. In vertical panels the visible bounds ranged from 12×16 at Disabled,
100% and opt-out to 10×16 at 175% and 200%; each measured icon remained
clickable. MiniPager cells changed the selected desktop in every case, and the
scaled miniature-window bounds were too small for its icon, so the icon was
omitted without disabling the cell.

The preset matrix passed 16/16 cases: Tiny, Small, Normal and Large in both
orientations at 100% and 200%. A single window was activated/minimized and the
MiniPager selection changed. Artifacts include per-case captures, geometry,
interaction records, exact runtime maps and wrapper hashes.

The isolated XEmbed sample-client runs provide compatibility evidence (report
section 91). Their test stage includes the applet desktop entry and `.la` file;
when `systemtray_panelapplet.so` is present, this runner requires its exact
canonical path in live process maps. Without the module in the supplied stage,
the normal Taskbar/MiniPager tests remain valid and do not claim XEmbed coverage.
The sample clients received transient ConfigureNotify dimensions 22×35 followed
by 22×22; the responsive client repainted to the offered dimensions and the
fixed-content client retained its 16×16 content. In Custom16, windows are offset
by −3 px on the narrow axis and the parent clips their visible paint to its 16 px
content. The temporary client fixture did not select or assert button events, so
XEmbed hit-testing remains unproven. No resizing policy for external clients is
implied.

A focused current-branch/master differential is now recorded in report section
91 and `rfc-drafts/INTEGRATION.md`: 24 matched Disabled/1.0 pairs for Taskbar,
MiniPager, presets and Custom panels produced equal panel geometry, interaction
transitions and AE=0 panel crops. This is not a full Kicker or desktop baseline.
The test stage used the same Twin Plastik decoration, but the TQt Plastik widget
style was not observed mapped in the Kicker process. No Kicker product change
was needed for the tested custom-size behavior; configured thickness remains a
user constraint.
