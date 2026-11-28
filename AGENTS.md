<!-- agents-md-meta
module: tdebase
tree: main/core/tdebase/AGENTS.md
dependencies: avahi-tqt, libart-lgpl, tde-cmake, tdelibs
consumers: 22
-->

# AGENTS.md — tdebase

## Purpose

`tdebase` is the second mandatory package of the Trinity Desktop Environment,
beside `tdelibs`. It provides the desktop shell and the infrastructure that
turns the core libraries into a usable session: the panel, desktop, window
manager, session manager, display manager, Control Center, file manager,
terminal, I/O slaves, help system, crash handler, menu entries and extensive
user documentation. The authoritative graph records 22 direct consumers, mainly
core add-on modules, artwork, themes and applications that depend on the desktop
contracts. Changes to desktop files, Control Center module names, I/O-slave
names or session behaviour affect the whole desktop.

## Role in the TDE source tree

This repository is `main/core/tdebase`, with this guide at
`main/core/tdebase/AGENTS.md`. Its parent folder guide is
[main/core/AGENTS.md](../AGENTS.md). The authoritative module graph is
[main/.metadata/tde_module_dependencies.json](../../.metadata/tde_module_dependencies.json).
It is consumed by modules such as `tdeaddons`, `tdeartwork`, `tdetoys`,
`tdeutils`, window-manager themes and several applications; the graph is the
authoritative list and should not be copied into this file.

## Layout

- The top-level CMakeLists.txt adds a small set of core subdirectories such as tdmlib/ and kcontrol/.
- [CMakeLists.txt](CMakeLists.txt) then gates the rest of the tree with
  `BUILD_*` component switches (all defaulting through `BUILD_ALL`) and `WITH_*`
  feature options. Examples are `BUILD_TWIN`, `BUILD_KDESKTOP`, `BUILD_KICKER`,
  `BUILD_KONQUEROR`, `BUILD_TDM`, `BUILD_TDEIOSLAVES` and `WITH_PAM`.
- ConfigureChecks.cmake and config.h.cmake provide feature detection and generated configuration.
- [ConfigureChecks.cmake](ConfigureChecks.cmake) finds TQt and TDE, checks X11
  extensions, PAM, LDAP, SASL, D-Bus, libart and optional hardware backends;
  [config.h.cmake](config.h.cmake) is the template for the generated `config.h`,
  which is a build product and must never be committed.
- Desktop and control-center components live in dedicated subdirectories such as kdesktop/, kicker/ and kcontrol/.
- The tree also contains `konqueror/`, `konsole/`, `twin/`, `tdm/`, `ksmserver/`,
  `ksplashml/`, `khelpcenter/`, `drkonqi/`, `libkonq/`, `tdeioslave/`,
  `tdeprint/`, `kate/`, `l10n/`, `translations/`, `pics/`, `applnk/` and `doc/`.
  [kdesktop/CMakeLists.txt](kdesktop/CMakeLists.txt),
  [kicker/CMakeLists.txt](kicker/CMakeLists.txt) and
  [kcontrol/CMakeLists.txt](kcontrol/CMakeLists.txt) are representative
  component build entrypoints.
- CMakeL10n.txt drives translations, while doc/ and applnk/ hold documentation and desktop entries.
- [CMakeL10n.txt](CMakeL10n.txt) uses the TDE translation macros with the POT
  source in the sibling `tde-i18n` tree; [doc/CMakeL10n.txt](doc/CMakeL10n.txt)
  and [applnk/CMakeL10n.txt](applnk/CMakeL10n.txt) cover those subtrees.
- [README](README) is the current directory overview, but its autotools option
  text and `--enable-debug` advice are historical. [INSTALL](INSTALL) is generic
  autotools text that points to the central build wiki. [README.pam](README.pam)
  documents PAM setup, and [tde_release_notes](tde_release_notes) is an autostart
  helper that opens the Docbook release notes, not a build document.
- [COPYING](COPYING) and [COPYING-DOCS](COPYING-DOCS) carry the code and
  documentation license texts. Build files use the GPL version 2 or later
  header block.
- Deliberately absent: there is no `COMPILING` file, no `changes-*` file, no
  registered CTest suite, no CI configuration, no linter, no `.gitignore` and no
  in-tree packaging metadata. `BUILD_CRASHTEST` builds a manual crash-test
  program in `drkonqi/`; it is not an automated test suite.

## Build and verify

This module is built with CMake and the TDE macro package.
[CMakeLists.txt](CMakeLists.txt) includes `TDEVersion`, `TDEMacros` and
`TDESetupPaths`; [ConfigureChecks.cmake](ConfigureChecks.cmake) runs
`tde_setup_compiler_flags()`, feature probes and `find_package( TQt )` and
`find_package( TDE )`; the root file appends `TQT_CXX_FLAGS` and adds
`-Wl,--no-undefined` to shared and module links. Use `BUILD_ALL` or individual
`BUILD_*` switches to select components and `WITH_*` switches to select
features. The root file documents that `WITH_PAM` overrides `WITH_SHADOW` and
that `WITH_XCOMPOSITE` needs `WITH_XRANDR` and `WITH_XFIXES`.

Exact configure flags for a distribution build come from `debian/rules` in the
separate `packaging` repository, not from the autotools text in [INSTALL](INSTALL).
Libraries and plugins are declared with `tde_add_library()` as `SHARED`,
`STATIC` or `STATIC_PIC`, with explicit `VERSION` values in component build
files such as `libkonq/`, `kicker/` and `twin/`; those versions and exported
symbols are downstream contracts. TQt is consumed through CMake. The threaded
TQt pkg-config entrypoint `tqt-mt` is queried by
[tqt3integration/ConfigureChecks.cmake](tqt3integration/ConfigureChecks.cmake)
for the plugin directory; preserve that renamed toolchain name and do not add a
separate qmake build path.

There is no automated test suite or CTest registration in this repository. The
`make check` wording in [INSTALL](INSTALL) is generic autotools text and does
not describe a test target here. Verify a change by configuring the affected
`BUILD_*` components, building them, and checking that the installed desktop
entries, Control Center modules, I/O slaves and documentation land in the
expected TDE directories. Generated `config.h`, Makefiles, moc and ui output,
object files, built binaries and apidoc output are build products and must never
be committed.

## Conventions

- Preserve TDE naming contracts for DSOs and desktop components: `kcm_*` Control
  Center modules, `tdeio_*` I/O slaves, `kded_*` daemons and the panel-applet
  names used by consumers. Do not change installed desktop file names or service
  types without a deliberate compatibility decision.
- Keep explicit `VERSION` values and exported symbols in `tde_add_library()` calls
  stable unless an ABI change is intended; consumers such as themes and add-on
  modules link these libraries.
- Use relative links and tree-root-relative labels in documentation. Keep the
  GPL version 2 or later build-file headers and the documentation license in
  [COPYING-DOCS](COPYING-DOCS).
- Treat `config.h`, generated Makefiles, moc/ui output, apidoc output and built
  binaries as uncommittable. There is no in-tree `.gitignore`, so review the
  working tree before committing.
- Keep packaging, release and branch-specific material in the separate
  `packaging` repository; this module contains source and build definitions only.

## Dependencies

This module directly depends on the following TDE modules:

- [avahi-tqt](../../dependencies/avahi-tqt/AGENTS.md)
- [libart-lgpl](../../dependencies/libart-lgpl/AGENTS.md)
- [tde-cmake](../../dependencies/tde-cmake/AGENTS.md)
- [tdelibs](../tdelibs/AGENTS.md)

Read each dependency guide listed above before working in this repository. Then follow the dependency links inside those guides and continue recursively until the whole dependency chain has been reviewed.

Authoritative dependency graph: [main/.metadata/tde_module_dependencies.json](../../.metadata/tde_module_dependencies.json).
