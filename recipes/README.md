# Q4Wine installation recipes

A recipe describes how to prepare a prefix for one application and install
it: Windows version, winetricks dependencies, installer steps, registry
tweaks, DLL components, and the launchers to add to Q4Wine afterwards.

Recipes are loaded from, in order (a later file with the same `id` wins):

1. the recipes installed with Q4Wine (`<prefix>/share/q4wine/recipes`),
2. directories in `$Q4WINE_RECIPES_PATH` (colon separated),
3. your own recipes in `~/.local/share/q4wine/recipes`.

Validate a recipe with `q4wine-ctl recipe check FILE.yml`.

## Schema

```yaml
id: my-app                  # required, lowercase [a-z0-9._-]
name: My App 1.0            # required
category: Office            # grouping in the recipe browser
description: One line.
notes: Known issues and tips, shown before running.

prefix:                     # used when the recipe creates a new prefix
  arch: win64               # win64 (default) or win32
  windows: win10            # winecfg -v value, applied before the steps
  runner: kron4ek-wine-...  # optional hint; the user picks the runner

dependencies:               # winetricks verbs, installed before the steps
  - corefonts
  - vcrun2022

steps:
  - action: install         # run an .exe or .msi installer
    label: Main installer
    url: https://...        # https only, sha256 required
    sha256: <64 hex chars>
    file_name: setup.exe
    arguments: [/S]
    success_codes: [0, 3010]   # default: 0, 1641, 3010
  - action: install         # ...or ask the user for a local file
    local: true
    prompt: Select setup.exe from the installation media
    patterns: ["setup.exe", "*.exe"]
  - action: winetricks
    verbs: [msxml6, riched20]
  - action: windows
    version: win7
  - action: registry
    reg: |
      REGEDIT4

      [HKEY_CURRENT_USER\Software\Wine\Direct3D]
      "renderer"="gl"
  - action: override
    dlls: {riched20: "native,builtin"}
  - action: component       # DXVK / VKD3D-Proton
    type: dxvk
    version: latest         # or a name such as dxvk-3.1.1
  - action: wine            # run a Wine program, e.g. regsvr32
    program: regsvr32
    arguments: [/s, "C:\\Program Files\\App\\control.ocx"]

checks:                     # must exist afterwards, else the run fails
  - C:\Program Files\My App\app.exe

launchers:                  # added to the prefix in Q4Wine
  - name: My App
    path: C:\Program Files\My App\app.exe
    arguments: ""
    folder: Office
```

Recipes never run shell commands: every step maps to a Wine tool, winetricks,
or a verified download.
