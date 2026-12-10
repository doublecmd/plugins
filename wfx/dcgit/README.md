# dcgit — TortoiseGit-Inspired Git Context Menu & WFX Plugin for Double Commander

A Git integration suite and virtual filesystem (`wfx://Git`) plugin for [Double Commander](https://doublecmd.sourceforge.io/) on Linux (Wayland and X11). `dcgit` brings TortoiseGit-style context menus, status icon emblems, quick working-tree micro-dialogs, external Git GUI orchestration, and a repository dashboard directly into Double Commander.

Ships as **two native toolkit builds** sharing the same `dcgit_core` C++20 engine:
- **Qt6 build:** `dcgit_qt6.wfx` + `dcgit_qt6`
- **GTK3 build:** `dcgit_gtk3.wfx` + `dcgit_gtk3`

Install whichever variant matches your Double Commander widgetset (`Qt6` or `GTK3`), keeping the `.wfx` library and its companion `dcgit_<toolkit>` binary in the same plugin directory.

---

## Screenshots

### Context Menu & Status Emblems in Double Commander
![Context Menu and Status Emblems](dcgit.png)

### `wfx://Git` Virtual Filesystem Panel
![wfx://Git Virtual Filesystem Panel](dcgit_repos.png)

### External Tools Configuration
![External Tools Configuration](dcgit_settings.png)

### Context Menu Integration & Bookmarked Repositories
![Context Menu Integration and Bookmarked Repositories](dcgit_integration_repositories.png)

---

## Capabilities

### 1. Context-Aware Git Actions
`dcgit` inspects the selected file(s) or folder(s) (`git status --porcelain=v2 -z`) and presents only the actions relevant to the current working-tree, index, conflict, or bisect state:

- **Diff & Merge Delegation**
  - **Diff**: Compare modified/staged files against `HEAD` (or directory-diff folders) in your configured Diff viewer (`meld`, `kdiff3`, `kompare`, or `doublecmd -C`).
  - **Diff Selected Files**: Select any two files—even outside a Git repository—and compare them side by side.
  - **Diff with Previous Version (`HEAD~1`)**: Inspect changes introduced in the last revision.
  - **Edit Conflicts & Mark as Resolved**: Launch `git mergetool` on conflicted (`U`) files and mark resolved paths with one click.
- **History, Blame & Commits**
  - **Git Commit...**: Launch your preferred commit GUI (`git gui`, `git-cola`, `gitg --commit`, `lazygit`, etc.) rooted at the repository worktree.
  - **Show Log**: Open commit history scoped to the selected file (`--follow`), directory, or repository (`gitk`, `qgit`, `gitg`, `lazygit`, `tig`).
  - **Revision Graph**: View full branch/tag topology (`--all --simplify-by-decoration`).
  - **Blame**: Open line-by-line blame annotations for any tracked file.
- **Working Tree & Index Operations**
  - **Add / Stage** & **Unstage**: Stage untracked/modified items or unstage index changes (`git restore --staged`).
  - **Revert (Discard Changes)...**: Interactive checklist dialog to discard uncommitted changes on selected paths.
  - **Clean Up (Untracked)...**: Live dry-run checklist of untracked files/folders with an optional *Include ignored files (`-x`)* toggle.
  - **Delete (Keep Local)...**: Stop tracking committed files or folders (`git rm --cached -r`) without deleting them from disk.
  - **Add to Ignore List**: Nested submenu generating exact-name, wildcard (`*.ext`), or directory rules targeting the root `.gitignore`, the current subdirectory's `.gitignore`, or `.git/info/exclude`.
- **Branches, Stashes, Remotes & Bisect**
  - **Switch / Create Branch...**: Searchable branch and tag switcher with one-step branch creation (`-b`) and optional auto-stash.
  - **Stash Save & Stash List**: Save stashes (with optional message and `--include-untracked`), or inspect existing stashes to **Pop**, **Apply**, **Diff** (in your configured Diff tool), or **Drop**.
  - **Pull / Push / Fetch**: Live streaming command output window with cancellation support while preserving your `~/.gitconfig`, SSH agent, `~/.ssh/config` host aliases, and commit-signing hooks.
  - **Bisect**: Start a bisect session; while bisecting is active, **Bisect Good**, **Bisect Bad**, **Bisect Skip**, and **Bisect Reset** are promoted automatically to the top of the menu.
- **Clipboard Helpers (*Copy Git Info*)**
  - Copy repository-relative path, short `HEAD` SHA, full `HEAD` SHA, or an HTTPS **GitHub / GitLab Web Permalink** (automatically resolving custom `~/.ssh/config` host aliases via `ssh -G`).

---

### 2. Selectable Context Menu Integration Modes

Under **Settings → Integration & Repositories**, you can choose how `dcgit` integrates with Double Commander and switch modes at any time:

| Mode | Where Actions Appear | Notes |
| :--- | :--- | :--- |
| **Disabled / Manual** | Hotkey, toolbar button, or `wfx://Git` only | Keeps context menus untouched. |
| **Mode 1: `Actions → Git...` Popup** | Single item under DC's `Actions` menu | Opens a fast type-to-filter popup window (`--popup`). 100% user-space (`extassoc.xml`). |
| **Mode 2: `Actions → Git <Action>`** | Flat subitems directly inside DC's `Actions` menu | Direct one-click actions (`Git Diff`, `Git Commit...`, `Git Show Log`, `Git Revert...`, etc.) in `extassoc.xml`. 100% user-space. |
| **Mode 3: Main Right-Click Nested Submenus** | Top-level right-click menu + `Git (...) ▸` nested submenus | Uses Double Commander's built-in `uRabbitVCS` hook (installed once via `pkexec`). Promotes primary actions (`Git Diff`, `Git Commit...`) to the main menu, groups remaining actions & submenus under `Git (<repo> [<branch>])`, and supports optional **Git status icon emblems** on files and folders. |

---

### 3. `wfx://Git` Virtual Filesystem (`\\\Git\`)

Accessible from Double Commander's Network / Virtual File System panel (`wfx://Git`):

- **Root (`/`):** Lists your bookmarked repositories with custom **Branch**, **Status** (dirty count, ahead/behind, merge/rebase/bisect flags), and **Path** columns.
  - **`F7` (`MkDir`):** Bookmark a local Git repository folder.
  - **`F8` (`Delete`):** Remove a bookmark from `dcgit` (never deletes files on disk).
  - **`Alt+Enter` (or `Options → Plugins → WFX → Configure`):** Open `dcgit Settings`.
- **Inside a Repository (`/<repo>/`):** Displays `[Open Repo in Panel]` followed by a flat list of all modified, staged, untracked, and conflicted files across the repository (e.g. `[M] src ── main.cpp`):
  - **`Enter` on `[Open Repo in Panel]`:** Switches Double Commander's active panel directly to that local directory on disk.
  - **`Enter` on a changed file:** Opens the file in your configured **Diff** (or **Merge**) tool.
  - **`F3` / `F4` / `Ctrl+Q`:** View, Edit, or QuickView the real local file on disk (`FsGetLocalNameW`).
  - **`Alt+Enter`:** Open the `dcgit` action menu for that file.
  - **`F8` (`Delete`):** Open the **Revert** (or **Clean Up**) confirmation dialog for that file.

---

### 4. Tool Configuration & Placeholders

Settings are stored in `~/.config/doublecmd/dcgit.ini`. Clicking **Auto-Detect Installed Tools** probes `PATH` for common GUI and TUI tools (`meld`, `kdiff3`, `kompare`, `gitk`, `qgit`, `gitg`, `git gui`, `git-cola`, `lazygit`, `tig`, and terminal emulators) and pre-populates editable command templates supporting:

- `{file1}`, `{file2}`, `{file}` — absolute file paths for diff/single-file tools
- `{relpath}` — path relative to the repository worktree root
- `{repo}` — repository worktree root path
- `{terminal}` — expands to your configured terminal launcher prefix (e.g. `konsole -e`, `wezterm -e`, `kitty`, `alacritty -e`) for TUI tools such as `lazygit` or `tig`

---

## Building

### Prerequisites
- CMake ≥ 3.16 and a C++20 compiler (`g++` or `clang++`)
- `git` CLI at runtime
- **Qt6 build (`ENABLE_QT6=ON`):** Qt6 (`Core`, `Gui`, `Widgets`)
- **GTK3 build (`ENABLE_GTK3=ON`):** GTK3 (`gtk+-3.0` via `pkg-config`)
- *(Optional, for Mode 3 inline menu & icon emblems)*: `python3` and `python-dbus` / `python-gobject`

### Build Steps

```bash
cd wfx/dcgit
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . -j$(nproc)
```

Generated artifacts in `build/`:
- `dcgit_qt6.wfx` and `dcgit_qt6`
- `dcgit_gtk3.wfx` and `dcgit_gtk3`

---

## Installation in Double Commander

1. Copy `dcgit_qt6.wfx` and `dcgit_qt6` (or `dcgit_gtk3.wfx` and `dcgit_gtk3`) into the same plugin folder (e.g. `~/.config/doublecmd/plugins/wfx/dcgit/`).
2. In Double Commander, open **Configuration → Options → Plugins → WFX** and click **Add**, selecting `dcgit_qt6.wfx` (or `dcgit_gtk3.wfx`).
3. Select **Git** in the WFX list and click **Configure**:
   - In **External Tools**, verify or customize your tools (or click **Auto-Detect Installed Tools**).
   - In **Integration & Repositories**, select your preferred **Context Menu Mode**, click **Apply Integration Now**, and bookmark any repositories you want listed under `wfx://Git`.
4. *(Optional)* Bind a toolbar button or hotkey in Double Commander to open the searchable Git palette from anywhere (including empty folders):
   - **Command:** `/path/to/dcgit_qt6` (or `dcgit_gtk3`)
   - **Parameters:** `--popup --active-panel %Ds --target-panel %Dt --filelist %LU`
