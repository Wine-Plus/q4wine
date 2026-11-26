# Q4Wine modernization: audit and implementation plan

Branch: `modern-wine-manager` (forked from upstream `brezerk/q4wine` @ `a77eec5`, v1.4.2).
Functional reference: Bottles 67.7 (`bottlesdevs/Bottles` @ `f373047`).

Goal: turn Q4Wine into a feature-complete Wine manager for difficult Windows
*applications* while keeping its compact, power-user Qt Widgets interface and
all existing functionality.

---

## 1. Audit: Q4Wine 1.4.2

### 1.1 Structure

| Component | Role |
|---|---|
| `libq4wine-core` (`src/q4wine-lib`, part of `src/core/database`) | Shared library loaded with `QLibrary` by every binary. Settings, paths, image mounting, desktop files, process list, `runWineBinary()`. Links Qt Widgets (it shows message boxes). |
| `q4wine` (`src/q4wine-gui`) | Qt Widgets GUI. Main window tabs: Programs, Processes, Setup, Prefixes, Logging. Dialogs: prefix settings, version manager, icon settings, fake-drive settings, wizard. |
| `q4wine-helper` (`src/q4wine-helper`) | Runs one Wine program: builds an environment string, fills the prefix's `run_string` shell template, executes it with `popen()`, stores stdout + exit code in the `logging` table, notifies the GUI over a `QLocalSocket`. |
| `q4wine-cli` (`src/q4wine-cli`) | Flat flag-based CLI: list prefixes/dirs/icons, run icons/binaries, mount images, kill wineserver. |

Data: one SQLite database at `~/.config/q4wine/db/generic.dat`.
Tables: `prefix`, `dir`, `icon`, `last_run_icon`, `images`, `logging`,
`providers`, `sysconfig` (winetricks verb cache), `versions`.
Schema migrations are ad-hoc `ALTER TABLE` calls in `src/core/database/db.cpp`.

### 1.2 Feature inventory

* **Prefixes**: create (wizard), import existing, per-prefix Wine version,
  arch, CD-ROM mount point, custom run-string template. Fake-drive editor
  (registry-backed settings: drives, desktop, audio, fonts, etc. via
  `src/core/registry.cpp`, which writes `.reg` files and imports them with regedit).
* **Programs ("icons")**: per-prefix folders of launchers with args, working
  dir, WINEDEBUG, DLL overrides, virtual desktop, nice, locale, pre/post-run
  scripts, console mode. `.desktop` file generation.
* **Wine versions** (`versions` table, `src/q4wine-gui/versions.cpp`): a
  *manually entered* set of paths (wine, wineserver, loader, 32/64-bit DLL
  dirs). No discovery, download, or install.
* **Dependencies**: winetricks. The script is downloaded with wget into
  `~/.config/q4wine/winetricks`, parsed with regexes to fill `sysconfig`, and
  verbs run inside a terminal emulator. Installed state comes from
  `winetricks.log`.
* **Backup**: whole-prefix `tar -cjf` export/import (`prefixcontrolwidget.cpp`).
  No snapshots.
* **Diagnostics**: per-run log (exit code + combined output) in the
  `logging` table. Process list with kill/renice. No health check.
* **Media**: ISO/NRG mount via fuseiso or sudo/mount.

### 1.3 Architectural weaknesses relevant to the new features

1. **Shell-template execution.** `WineObject::runSys()` builds one shell
   string (`%ENV_BIN% %ENV_ARGS% ... %WINE_BIN% %PROGRAM_BIN% ...`) and runs it
   with `popen()`. Quoting is manual (`getStrictEscapeString`). User-visible
   and power-user-friendly (custom run strings), but fragile and unsuitable for
   backend automation. **Kept unchanged for launching user programs**; new
   backend code runs Wine tools with `QProcess` and an explicit argv and
   environment (no shell).
2. **No backend layer.** Business logic is spread across widgets
   (e.g. export/import lives in `PrefixControlWidget`, winetricks in a widget
   class). The core library depends on Qt Widgets.
3. **Versions are path records**, not managed objects.
4. **No tests.**
5. Network code is minimal (`httpcore.cpp`, AppDB only, disabled by default).

## 2. Audit: Bottles 67.7 (backend only)

Python + GTK4/libadwaita. Each bottle is a directory with a `bottle.yml`
holding all state. Key backend subsystems:

| Area | Bottles implementation |
|---|---|
| Component repo | Public YAML indexes, commit-pinned on raw.githubusercontent.com with a proxy fallback. Components: `index.yml` maps names to `{Category, Sub-category, Channel}`; manifest at `<Category>/[<Sub-category>/]<name>.yml` with `File: [{file_name,url,file_checksum(md5),rename}]` and `Post: [{action: rename, source, dest}]`. Cached under `~/.local/share/bottles/temp/repositories`. |
| Runners | Extracted to `~/.local/share/bottles/runners/<name>`. Also discovers system Wine (`sys-wine-X`) and Steam Proton. Resolves `bin/wine`, sets `LD_LIBRARY_PATH` to the runner's lib dirs. Disables `winemenubuilder`. Changing runner runs `wineboot -u` and re-applies DLL overrides. |
| Dependencies | Own manifest format (`Steps:` with `install_exe`, `cab_extract`, `copy_dll`, `override_dll`, `register_dll`, `set_register_key`, `install_fonts`, `set_windows`, ...), recursive `Dependencies:`, MD5-verified shared download cache. Winetricks is not used. |
| DXVK / VKD3D / NVAPI | From the components repo. DLLs copied into `system32`/`syswow64`, originals backed up as `<dll>.bck`, `native,builtin` overrides written to `HKCU\Software\Wine\DllOverrides` via one `reg import` bundle. Uninstall restores the backup or the runner's builtin DLL. Gated on `vulkaninfo`. |
| Snapshots | `fvs2` (external Go binary, deduplicated 1 MiB blocks) in `<bottle>/.fvs2`. Backups: config-only (`bottle.yml`) or full `tar.gz`. |
| Installers | YAML recipes: `Dependencies`, `Parameters` (dxvk, vkd3d, ...), `Steps` (`install_exe`/`install_msi` with url or user-supplied local file, `run_winecommand`, `run_script`, `update_config`), `Checks`, `Executable` (registered as a launcher). |
| Diagnostics | Health check (display, GPU, Vulkan, glibc, disk, RAM), journal, crash log, `WINEDEBUG=fixme-all` default, `winedbg`-based process list. |
| Launch | Environment assembled in code (no shell templates for the env), `WINEDLLOVERRIDES` built per launch, sync (esync/fsync/ntsync) detection, optional bwrap sandbox. Exit codes of `.exe` installers captured via a `.bat` wrapper. |

Reference reports: `ref/Bottles` (shallow clone, not part of this repo).

## 3. Gap analysis

Legend: ✅ present, ⚠️ partial, ❌ missing in Q4Wine.

| Capability | Q4Wine | Bottles | Plan |
|---|---|---|---|
| Manual Wine version paths | ✅ | ⚠️ | keep |
| Discover system / installed Wine builds | ❌ | ✅ | **P1** |
| Download/verify/install/remove Wine builds | ❌ | ✅ | **P1** |
| Proton as a runner (apps) | ❌ | ✅ | P1 (runner type, no Steam runtime) |
| Dependency installation | ⚠️ winetricks in terminal | ✅ own manifests | **P2**: provider abstraction, winetricks headless with progress + log; Bottles-style manifests as a later provider |
| DXVK / VKD3D-Proton install/remove/version | ❌ | ✅ | **P3** |
| Prefix snapshots (create/list/restore/delete) | ❌ | ✅ | **P4** |
| Full backup export/import | ⚠️ tar.bz2 | ✅ | P4: reuse snapshot archive format |
| Installation recipes | ❌ | ✅ | **P5** |
| Health check / diagnostics report | ❌ | ✅ | **P6** |
| Per-run logs | ✅ (DB) | ✅ | keep; add log export in diagnostics |
| WINEDEBUG presets | ⚠️ free text | ⚠️ | P6 |
| Process list / kill | ✅ | ✅ | keep |
| Registry/fake drive editor | ✅ (richer than Bottles) | ⚠️ | keep |
| Per-prefix environment variables | ❌ | ✅ | P7 |
| Windows version per prefix | ✅ (fake drive) | ✅ | keep |
| Sync (esync/fsync/ntsync) toggles | ❌ | ✅ | P7 |
| Sandbox (bwrap) | ❌ | ✅ | P7 (optional) |
| Prefix templates | ❌ | ✅ | P7 (on top of snapshots) |
| Gaming overlays (gamescope, mangohud...) | ❌ | ✅ | out of scope (apps only) |
| Game library / launcher integrations | ❌ | ✅ | out of scope |

## 4. Target architecture

```
q4wine (GUI, Qt Widgets) ──┐
q4wine-cli (unchanged)  ───┼── libq4wine-core (unchanged API)
q4wine-helper (unchanged) ─┘
        │
        └── links ──► q4wine-backend (NEW static lib, Qt Core + Network only)
q4wine-ctl (NEW CLI) ─────► q4wine-backend
tests/ (NEW, QtTest) ─────► q4wine-backend
```

`src/backend/` is GUI-free and has no dependency on `corelib`, so it is unit
testable and usable from the CLI. Namespace `q4w`.

| Module | Responsibility | Reuses |
|---|---|---|
| `Paths` | XDG data/cache dirs: `~/.local/share/q4wine/{runners,components}`, `~/.cache/q4wine/downloads` | `QStandardPaths` |
| `Downloader` | Synchronous-with-progress HTTP download to `.part` → rename, MD5/SHA-256 verification, shared cache keyed by URL hash + filename | `QNetworkAccessManager` |
| `Archive` | Safe extraction (no absolute paths, no `..`, no extraction through symlinks) and tar.zst creation | **libarchive** |
| `ComponentRepository` | Fetch + cache Bottles' public components index and manifests (pinned commit, proxy fallback, `Q4WINE_COMPONENTS_REPO` override incl. `file://`) | **yaml-cpp** |
| `WineRunner` / `RunnerManager` | Runner = a Wine build (system, managed, or custom path). Discover, install from repo, remove, and *register as a row in the existing `versions` table* so existing prefixes and the helper keep working unchanged | above |
| `WineTool` | Run Wine tools (`wineboot`, `reg`, `wineserver -k/-w`, `winecfg -v`) for a prefix via `QProcess` with an explicit environment | Wine's own tools |
| `PrefixInfo` | Prefix model: path, arch, runner; read from the existing DB or given directly | existing DB |
| `DependencyProvider` / `WinetricksProvider` | List verbs (`winetricks list-all`), installed verbs (`list-installed`), install headless (`-q`) with streamed log | **winetricks** |
| `DllComponentManager` | DXVK / VKD3D-Proton: install/remove a version into a prefix, back up originals, set/remove overrides in one `reg import`, record state in `<prefix>/.q4wine/components.json` | components repo, `wine reg` |
| `SnapshotManager` | Prefix snapshots as `tar.zst` + JSON metadata in `~/.local/share/q4wine/snapshots/<prefix-id>/`; safe restore (stop wineserver, extract to a sibling dir, atomic swap) | libarchive |
| `RecipeManager` | YAML recipes (bundled + user dir): runner hint, winetricks verbs, DLL components, Windows version, registry keys, installer steps (local file or URL with checksum), launcher registration in the existing `icon` table | all of the above |
| `Diagnostics` | Health check (Wine/runners, 32-bit support, Vulkan, OpenGL renderer, winetricks + helpers, disk, prefix sanity) as text/JSON | `vulkaninfo`, `glxinfo` if present |

Design rules:

* No shell in backend command execution; argv + `QProcessEnvironment` only.
* Prefer external Wine tools (`wine reg`, `wineboot`, `winecfg`, `winetricks`)
  and reusable libraries (libarchive, yaml-cpp) over re-implementation.
* Existing DB schema is only extended, never changed incompatibly.
  Backend state that does not need to be queried lives in JSON next to the
  prefix or snapshot.
* Long operations take a progress/log callback and a cancellation flag, so the
  GUI can run them on a worker thread and the CLI can print progress.

Build dependencies added (all packaged on Debian/Ubuntu, Fedora, Arch, openSUSE):
`libarchive` (`libarchive-dev` / `libarchive-devel`), `yaml-cpp`
(`libyaml-cpp-dev` / `yaml-cpp-devel`). Qt6 Test is part of qtbase.

## 5. Implementation plan (incremental)

Each increment: backend module + unit tests + `q4wine-ctl` subcommand +
Qt Widgets UI, committed separately, building and passing tests.

| # | Increment | Done when |
|---|---|---|
| P0 | Backend skeleton: CMake target, `Paths`, `Downloader`, `Archive`, `ComponentRepository`, QtTest harness, `q4wine-ctl` | tests pass; `q4wine-ctl repo list` lists runners from the live index |
| P1 | **Runners**: discovery, install/remove, registration into `versions`; GUI: "Runners" dialog (opened from the Prefixes tab toolbar and from the Version manager) | install Kron4ek build, select it for a prefix in the existing prefix settings, run a program |
| P2 | **Dependencies**: provider interface + headless winetricks with log/progress; GUI: progress dialog for the existing Setup tab instead of a terminal (terminal mode kept as an option) | install a verb from GUI and CLI with captured log |
| P3 | **DXVK / VKD3D-Proton**: install/remove/version per prefix; GUI: "Components" page in prefix settings | install + uninstall roundtrip restores builtin DLLs |
| P4 | **Snapshots**: create/list/restore/delete, optional auto-snapshot before dependency/recipe installs; GUI: snapshots dialog from prefix context menu | restore returns prefix byte-identical (verified in tests) |
| P5 | **Recipes**: schema, validator, executor, bundled examples; GUI: recipe browser + run dialog | recipe creates prefix, installs deps, runs installer, adds launcher |
| P6 | **Diagnostics**: health check, prefix check, WINEDEBUG presets, report export; GUI: Diagnostics dialog (Help menu) | report generated in GUI and CLI |
| P7 | Later: per-prefix env vars + sync toggles, prefix templates, optional bwrap sandbox, Bottles dependency manifests as a second provider, gradual move of the helper away from `popen()` while keeping custom run-string templates | — |

Risks / decisions:

* Reusing the Bottles components repository means trusting its MD5
  checksums. MD5 detects corruption but is not a security guarantee; the
  downloads themselves come from the upstream projects' GitHub releases over HTTPS.
  The repo URL is overridable.
* Managed runners are self-contained tarballs (Kron4ek builds are built for
  broad glibc compatibility); WoW64-only builds have no 32-bit DLL path, which
  the `versions` model allows (empty `wine_dllpath32`).
* Snapshots are full compressed archives (simple, robust, restorable with
  plain `tar`). Deduplication can come later if size becomes a problem.

## 6. Status (2026-11-26)

| # | Increment | State | Verified by |
|---|---|---|---|
| P0 | Backend skeleton, `q4wine-ctl`, tests | done | unit tests; live components index |
| P1 | Runners | done | unit + GUI tests; real install of `kron4ek-wine-11.21-staging-amd64`; WineTool integration test run against it |
| P2 | Dependencies (winetricks provider) | done | unit tests (fake winetricks), real catalog; GUI test |
| P3 | DXVK / VKD3D-Proton | done | unit tests; real-Wine test checks overrides in the registry and restored DLL bytes |
| P4 | Snapshots | done | byte-exact round trip incl. symlinks/modes/Unicode; truncated archive leaves prefix untouched |
| P5 | Recipes | done | validator tests; real 7-Zip recipe install into a fresh prefix (`Q4WINE_TEST_NETWORK=1`) |
| P6 | Diagnostics | done | log-analysis tests with Wine's real message formats; reports on this host |
| P7 | Later items | open | — |

Deviations from the plan:

* Prefix tools are one tabbed dialog per prefix (Dependencies, DXVK/VKD3D,
  Snapshots, Diagnostics) instead of separate dialogs and a prefix-settings
  page, which keeps the main window unchanged.
* The existing Setup tab (winetricks in a terminal) is kept as is; the new
  headless installation lives in the Dependencies tab.
* Fixed an upstream bug on the way: `make install` failed to find the
  translation files with Qt 6.8.

Still open (P7 and known gaps):

* Per-prefix environment variables and sync (esync/fsync/ntsync) toggles,
  prefix templates, optional bwrap sandbox, Bottles dependency manifests as a
  second provider.
* `q4wine-helper` still launches programs through the run-string shell
  template (unchanged on purpose); moving it to argv-based execution while
  keeping custom templates is a separate, compatibility-sensitive step.
* Runner changes from the existing prefix settings dialog do not run
  `wineboot -u` automatically (`q4wine-ctl prefix set-runner` does).
* New UI strings are not yet in the `.ts` translation files.
* GUI dialogs are tested offscreen; they have not been exercised in a full
  interactive Q4Wine session on a desktop yet.
