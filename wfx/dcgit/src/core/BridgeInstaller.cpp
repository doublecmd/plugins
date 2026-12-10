#include "BridgeInstaller.h"

#include "GitProcess.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>
#include <vector>

namespace dcgit {

namespace {

namespace fs = std::filesystem;

constexpr const char* kBridgeMarkerFile = "_dcgit_bridge_marker";
constexpr const char* kBridgeVersionTag = "dcgit-bridge-v1\n";

bool writeTextFile(const fs::path& path, const std::string& content, std::string* errorMessage = nullptr) {
    std::error_code ec;
    if (path.has_parent_path()) {
        fs::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::trunc);
    if (!out) {
        if (errorMessage) {
            *errorMessage = "Cannot write file: " + path.string();
        }
        return false;
    }
    out << content;
    return out.good();
}

std::string readTextFile(const fs::path& path) {
    std::ifstream in(path);
    if (!in) {
        return {};
    }
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string userDataHomeDir() {
    const char* xdgData = std::getenv("XDG_DATA_HOME");
    if (xdgData && *xdgData != '\0') {
        return std::string(xdgData);
    }
    const char* home = std::getenv("HOME");
    if (home && *home != '\0') {
        return std::string(home) + "/.local/share";
    }
    return "/tmp";
}

const char* kPyRootInit = R"PY(# dcgit bridge for Double Commander's uRabbitVCS integration
_DCGIT_BRIDGE = True

def package_version():
    try:
        with open("/proc/self/maps", "r", encoding="utf-8", errors="ignore") as f:
            maps = f.read()
        if "libgtk-x11-2.0" in maps:
            return "0.16.0"
    except Exception:
        pass
    return "0.19.0"
)PY";

const char* kPyContextMenuItems = R"PY(# Compatible MenuItem / MenuSeparator contract for Double Commander's rabbit-vcs.py

class MenuSeparator:
    pass


class MenuItem:
    def __init__(self, label="", icon="", callback_name=""):
        self.label = label
        self.icon = icon
        self.callback_name = callback_name

    def make_label(self):
        return self.label
)PY";

const char* kPyContextMenu = R"PY(# Dynamic Git context menu provider backed by dcgit (--dump-menu-json / --exec)
import configparser
import json
import os
import subprocess
from rabbitvcs.util.contextmenuitems import MenuItem, MenuSeparator


def _resolve_dcgit_ini_path():
    xdg = os.environ.get("XDG_CONFIG_HOME", "").strip()
    if xdg:
        return os.path.join(xdg, "doublecmd", "dcgit.ini")
    home = os.environ.get("HOME", "").strip()
    if home:
        return os.path.join(home, ".config", "doublecmd", "dcgit.ini")
    return "/tmp/dcgit.ini"


def _detect_host_toolkit_suffix():
    try:
        with open("/proc/self/maps", "r", encoding="utf-8", errors="ignore") as f:
            maps = f.read()
        if "libQt6" in maps or "libQt5" in maps:
            return "qt6"
        if "libgtk-3" in maps or "libgtk-x11-2.0" in maps:
            return "gtk3"
    except Exception:
        pass
    return ""


def _load_integration_settings():
    ini_path = _resolve_dcgit_ini_path()
    mode = "inline_rabbitvcs"
    helper = ""
    if os.path.isfile(ini_path):
        parser = configparser.ConfigParser(interpolation=None)
        try:
            parser.read(ini_path, encoding="utf-8")
            if parser.has_section("Integration"):
                mode = parser.get("Integration", "menu_mode", fallback="inline_rabbitvcs").strip()
                helper = parser.get("Integration", "helper_binary", fallback="").strip()
        except Exception:
            pass

    toolkit = _detect_host_toolkit_suffix()
    if helper and toolkit:
        parent = os.path.dirname(helper)
        sibling = os.path.join(parent, f"dcgit_{toolkit}")
        if os.path.isfile(sibling) and os.access(sibling, os.X_OK):
            helper = sibling

    if not helper or not os.path.isfile(helper):
        for candidate in ("dcgit_qt6", "dcgit_gtk3"):
            for path_dir in os.environ.get("PATH", "").split(":"):
                probe = os.path.join(path_dir, candidate)
                if os.path.isfile(probe) and os.access(probe, os.X_OK):
                    helper = probe
                    break
            if helper:
                break

    return ini_path, mode, helper


class MainContextMenuCallbacks:
    def __init__(self, helper_path, ini_path, paths):
        self._helper_path = helper_path
        self._ini_path = ini_path
        self._paths = list(paths)
        self._counter = 0

    def register_action(self, action_id):
        cb_name = f"dcgit_action_{self._counter}"
        self._counter += 1

        def _invoke(_menu_self, _unused=None, act=action_id):
            if not self._helper_path:
                return
            try:
                subprocess.Popen(
                    [self._helper_path, "--config", self._ini_path, "--exec", act] + self._paths,
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    start_new_session=True,
                )
            except Exception:
                pass

        setattr(self, cb_name, _invoke)
        return cb_name


class MenuBuilder:
    def __init__(self, structure, conditions, callbacks):
        self.structure = structure
        self.conditions = conditions
        self.callbacks = callbacks
        built = self._build_nodes(structure)
        self.menu = self.top_level_menu(built)

    def _build_nodes(self, nodes):
        result = []
        for item_obj, children in nodes:
            menu_node = self.make_menu_item(item_obj, 0)
            if children:
                sub_items = self._build_nodes(children)
                self.attach_submenu(menu_node, sub_items)
            result.append(menu_node)
        return result

    def make_menu_item(self, item, id_magic):
        return item

    def attach_submenu(self, menu_node, submenu_list):
        pass

    def top_level_menu(self, items):
        return items


def _clean_trailing_and_double_separators(nodes):
    cleaned = []
    for item_obj, children in nodes:
        is_sep = isinstance(item_obj, MenuSeparator)
        if is_sep and (not cleaned or isinstance(cleaned[-1][0], MenuSeparator)):
            continue
        cleaned.append((item_obj, children))
    while cleaned and isinstance(cleaned[-1][0], MenuSeparator):
        cleaned.pop()
    return cleaned


def _convert_json_items(json_items, callbacks):
    out = []
    for entry in json_items:
        if entry.get("separator"):
            out.append((MenuSeparator(), []))
            continue
        children_json = entry.get("children") or []
        label = entry.get("label", "")
        icon = entry.get("icon", "")
        action_id = entry.get("id", "")
        if children_json:
            sub_nodes = _clean_trailing_and_double_separators(
                _convert_json_items(children_json, callbacks)
            )
            out.append((MenuItem(label=label, icon=icon, callback_name=""), sub_nodes))
        else:
            cb_name = callbacks.register_action(action_id) if action_id else ""
            out.append((MenuItem(label=label, icon=icon, callback_name=cb_name), []))
    return _clean_trailing_and_double_separators(out)


class MainContextMenu:
    def __init__(self, sender, base_dir, paths, conditions=None):
        self.sender = sender
        self.base_dir = base_dir
        self.paths = [str(p) for p in (paths or [])]
        self.conditions = conditions

        ini_path, mode, helper = _load_integration_settings()
        self.callbacks = MainContextMenuCallbacks(helper, ini_path, self.paths)
        self.structure = []

        if mode != "inline_rabbitvcs" or not helper or not self.paths:
            return

        try:
            completed = subprocess.run(
                [helper, "--config", ini_path, "--dump-menu-json"] + self.paths,
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                timeout=2.5,
                text=True,
            )
            if completed.returncode != 0 or not completed.stdout:
                return
            payload = json.loads(completed.stdout)
        except Exception:
            return

        raw_items = payload.get("items") or []
        if not payload.get("valid_repo"):
            # Outside a git repo: only expose Diff Selected Files when 2 files are selected
            diff_two = [it for it in raw_items if it.get("id") == "diff_two"]
            if diff_two:
                self.structure.append((MenuSeparator(), []))
                for it in diff_two:
                    cb = self.callbacks.register_action("diff_two")
                    self.structure.append(
                        (MenuItem(label="Git Diff Selected Files", icon=it.get("icon", ""), callback_name=cb), [])
                    )
            return

        # TortoiseGit-style promoted top-level items + Git [branch] nested submenu
        promoted_ids = {"diff", "diff_two", "edit_conflicts", "commit"}
        promoted_nodes = []
        submenu_json_items = []

        for it in raw_items:
            act_id = it.get("id", "")
            if act_id in promoted_ids:
                lbl = it.get("label", "")
                if not lbl.startswith("Git "):
                    lbl = "Git " + lbl
                cb = self.callbacks.register_action(act_id)
                promoted_nodes.append((MenuItem(label=lbl, icon=it.get("icon", ""), callback_name=cb), []))
            else:
                submenu_json_items.append(it)

        submenu_nodes = _convert_json_items(submenu_json_items, self.callbacks)
        branch_badge = payload.get("branch") or "HEAD"
        header = payload.get("header") or f"Git [{branch_badge}]"
        submenu_label = f"Git ({header})" if not header.startswith("Git") else header

        self.structure.append((MenuSeparator(), []))
        self.structure.extend(promoted_nodes)
        if submenu_nodes:
            self.structure.append(
                (MenuItem(label=submenu_label, icon="git", callback_name=""), submenu_nodes)
            )
)PY";

const char* kPyCheckerService = R"PY(# Session D-Bus Git status checker for Double Commander file icon emblems
import configparser
import json
import os
import subprocess
import sys
import time

BUS_NAME = "org.google.code.rabbitvcs.RabbitVCS.Checker"
OBJECT_PATH = "/org/google/code/rabbitvcs/StatusChecker"
INTERFACE_NAME = "org.google.code.rabbitvcs.StatusChecker"


def _resolve_dcgit_ini_path():
    xdg = os.environ.get("XDG_CONFIG_HOME", "").strip()
    if xdg:
        return os.path.join(xdg, "doublecmd", "dcgit.ini")
    home = os.environ.get("HOME", "").strip()
    if home:
        return os.path.join(home, ".config", "doublecmd", "dcgit.ini")
    return "/tmp/dcgit.ini"


def start():
    try:
        subprocess.Popen(
            [sys.executable, "-m", "rabbitvcs.services.checkerservice", "--daemon"],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            start_new_session=True,
        )
        import dbus
        bus = dbus.SessionBus()
        deadline = time.monotonic() + 1.5
        while time.monotonic() < deadline:
            if bus.name_has_owner(BUS_NAME):
                return
            time.sleep(0.05)
    except Exception:
        pass


class _RepoStatusCache:
    def __init__(self):
        self._repos = {}
        self._non_repo_dirs = {}
        self._cfg_mtime = -1.0
        self._cfg_checked_at = 0.0
        self._emblems_enabled = True

    def emblems_enabled(self):
        now = time.monotonic()
        if now - self._cfg_checked_at < 1.5:
            return self._emblems_enabled
        self._cfg_checked_at = now
        ini_path = _resolve_dcgit_ini_path()
        try:
            st = os.stat(ini_path)
            if st.st_mtime == self._cfg_mtime:
                return self._emblems_enabled
            self._cfg_mtime = st.st_mtime
            parser = configparser.ConfigParser(interpolation=None)
            parser.read(ini_path, encoding="utf-8")
            mode = parser.get("Integration", "menu_mode", fallback="inline_rabbitvcs").strip()
            emb = parser.get("Integration", "enable_emblems", fallback="true").strip().lower()
            self._emblems_enabled = (mode == "inline_rabbitvcs") and (emb in ("1", "true", "yes"))
        except FileNotFoundError:
            self._emblems_enabled = True
        except Exception:
            pass
        return self._emblems_enabled

    def _find_repo(self, probe_dir):
        now = time.monotonic()
        for root in list(self._repos.keys()):
            if probe_dir == root or probe_dir.startswith(root + "/"):
                return root, self._repos[root]["git_dir"]

        exp = self._non_repo_dirs.get(probe_dir)
        if exp and now < exp:
            return None, None

        try:
            res = subprocess.run(
                ["git", "rev-parse", "--show-toplevel", "--absolute-git-dir"],
                cwd=probe_dir,
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                timeout=1.5,
                text=True,
            )
            if res.returncode != 0:
                self._non_repo_dirs[probe_dir] = now + 5.0
                return None, None
            lines = [ln.strip() for ln in res.stdout.splitlines() if ln.strip()]
            if len(lines) < 2:
                return None, None
            return os.path.realpath(lines[0]), lines[1]
        except Exception:
            return None, None

    def _git_state_stamp(self, git_dir):
        stamp = []
        for name in ("index", "HEAD"):
            try:
                stamp.append(os.stat(os.path.join(git_dir, name)).st_mtime_ns)
            except Exception:
                stamp.append(0)
        return tuple(stamp)

    def _refresh_repo(self, root, git_dir):
        file_map = {}
        dir_map = {}

        def _mark_ancestors(rel_path, status_rank):
            parent = os.path.dirname(rel_path)
            while parent and parent != ".":
                full_parent = os.path.join(root, parent)
                prev = dir_map.get(full_parent)
                if prev != "complicated":
                    dir_map[full_parent] = status_rank
                parent = os.path.dirname(parent)
            if dir_map.get(root) != "complicated":
                dir_map[root] = status_rank

        try:
            tracked = subprocess.run(
                ["git", "--no-optional-locks", "ls-files", "-z"],
                cwd=root,
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                timeout=2.0,
            )
            if tracked.returncode == 0:
                dir_map[root] = "normal"
                for raw_rel in tracked.stdout.split(b"\0"):
                    if not raw_rel:
                        continue
                    rel = raw_rel.decode("utf-8", errors="surrogateescape")
                    full = os.path.join(root, rel)
                    file_map[full] = "normal"
                    parent = os.path.dirname(rel)
                    while parent and parent != ".":
                        dir_map.setdefault(os.path.join(root, parent), "normal")
                        parent = os.path.dirname(parent)

            st_proc = subprocess.run(
                [
                    "git", "--no-optional-locks", "status",
                    "--porcelain=v2", "-z",
                    "--ignored=matching", "--untracked-files=normal",
                ],
                cwd=root,
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                timeout=2.0,
            )
            if st_proc.returncode == 0:
                tokens = st_proc.stdout.split(b"\0")
                idx = 0
                while idx < len(tokens):
                    tok = tokens[idx].decode("utf-8", errors="surrogateescape")
                    idx += 1
                    if not tok or tok.startswith("# "):
                        continue
                    if tok.startswith("1 ") or tok.startswith("2 "):
                        xy = tok[2:4]
                        spaces = 8 if tok.startswith("1 ") else 9
                        parts = tok.split(" ", spaces)
                        rel = parts[spaces] if len(parts) > spaces else ""
                        if tok.startswith("2 ") and idx < len(tokens):
                            idx += 1  # consume origPath
                        if not rel:
                            continue
                        st_name = "added" if xy[0] == "A" and xy[1] == "." else (
                            "deleted" if "D" in xy else "modified"
                        )
                        file_map[os.path.join(root, rel)] = st_name
                        _mark_ancestors(rel, "modified")
                    elif tok.startswith("u "):
                        parts = tok.split(" ", 10)
                        rel = parts[10] if len(parts) > 10 else ""
                        if rel:
                            file_map[os.path.join(root, rel)] = "complicated"
                            _mark_ancestors(rel, "complicated")
                    elif tok.startswith("? "):
                        rel = tok[2:].rstrip("/")
                        if rel:
                            file_map[os.path.join(root, rel)] = "unversioned"
                    elif tok.startswith("! "):
                        rel = tok[2:].rstrip("/")
                        if rel:
                            file_map[os.path.join(root, rel)] = "ignored"
        except Exception:
            pass

        self._repos[root] = {
            "git_dir": git_dir,
            "stamp": self._git_state_stamp(git_dir),
            "checked_at": time.monotonic(),
            "files": file_map,
            "dirs": dir_map,
        }

    def check_path(self, raw_path):
        if not self.emblems_enabled() or not raw_path:
            return "unknown"
        real_path = os.path.realpath(raw_path)
        probe_dir = real_path if os.path.isdir(real_path) else os.path.dirname(real_path)
        if not probe_dir or not os.path.isdir(probe_dir):
            return "unknown"

        root, git_dir = self._find_repo(probe_dir)
        if not root:
            return "unknown"

        now = time.monotonic()
        cached = self._repos.get(root)
        if (
            cached is None
            or (now - cached["checked_at"] > 2.0)
            or (cached["stamp"] != self._git_state_stamp(git_dir))
        ):
            self._refresh_repo(root, git_dir)
            cached = self._repos.get(root)
        if not cached:
            return "unknown"

        if real_path in cached["files"]:
            return cached["files"][real_path]
        if real_path in cached["dirs"]:
            return cached["dirs"][real_path]
        return "unknown"


def _decode_dbus_path(path_arg):
    if isinstance(path_arg, str):
        return path_arg
    try:
        return bytes(int(b) for b in path_arg).decode("utf-8", errors="surrogateescape")
    except Exception:
        return str(path_arg)


def _run_daemon():
    import dbus
    import dbus.mainloop.glib
    import dbus.service
    from gi.repository import GLib

    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    session_bus = dbus.SessionBus()
    if session_bus.name_has_owner(BUS_NAME):
        return 0

    bus_name = dbus.service.BusName(BUS_NAME, session_bus)
    loop = GLib.MainLoop()
    cache = _RepoStatusCache()

    class StatusCheckerObject(dbus.service.Object):
        def __init__(self):
            super().__init__(bus_name, OBJECT_PATH)

        @dbus.service.method(INTERFACE_NAME, out_signature="s")
        def CheckStatus(self, path, recurse=False, invalidate=True, summary=False):
            decoded = _decode_dbus_path(path)
            status = cache.check_path(decoded)
            return json.dumps({"content": status})

        @dbus.service.method(INTERFACE_NAME, in_signature="", out_signature="")
        def Quit(self):
            loop.quit()

    _checker = StatusCheckerObject()
    loop.run()
    return 0


if __name__ == "__main__":
    if "--daemon" in sys.argv:
        sys.exit(_run_daemon())
)PY";

std::string makeBadgeSvg(const char* fillHex, const char* innerSvgPath) {
    std::ostringstream svg;
    svg << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"24\" height=\"24\">\n"
        << "  <circle cx=\"12\" cy=\"12\" r=\"10.5\" fill=\"" << fillHex << "\" stroke=\"#ffffff\" stroke-width=\"1.8\"/>\n"
        << "  " << innerSvgPath << "\n"
        << "</svg>\n";
    return svg.str();
}

void stopRunningCheckerDaemonQuietly() {
    GitProcess::runCapture(
        "",
        {"dbus-send",
         "--session",
         "--type=method_call",
         "--dest=org.google.code.rabbitvcs.RabbitVCS.Checker",
         "/org/google/code/rabbitvcs/StatusChecker",
         "org.google.code.rabbitvcs.StatusChecker.Quit"});
}

} // namespace

std::string BridgeInstaller::detectSystemSitePackagesDir() {
    ProcessResult pyRes = GitProcess::runCapture(
        "",
        {"python3", "-c", "import sysconfig; print(sysconfig.get_path('purelib'), end='')"});
    if (pyRes.succeeded() && !pyRes.standardOutput.empty()) {
        return pyRes.standardOutput;
    }
    return {};
}

BridgeInstallState BridgeInstaller::inspectSystemBridgeState(std::string* sitePackagesOut) {
    std::string siteDir = detectSystemSitePackagesDir();
    if (sitePackagesOut) {
        *sitePackagesOut = siteDir;
    }
    if (siteDir.empty()) {
        return BridgeInstallState::NotInstalled;
    }

    std::error_code ec;
    fs::path rabbitDir = fs::path(siteDir) / "rabbitvcs";
    if (!fs::exists(rabbitDir, ec)) {
        return BridgeInstallState::NotInstalled;
    }
    if (fs::exists(rabbitDir / kBridgeMarkerFile, ec)) {
        return BridgeInstallState::DcGitBridgeInstalled;
    }
    return BridgeInstallState::ConflictingRabbitVcsInstalled;
}

bool BridgeInstaller::installUserHicolorEmblems(std::string* errorMessage) {
    fs::path emblemsDir = fs::path(userDataHomeDir()) / "icons" / "hicolor" / "scalable" / "emblems";
    std::error_code ec;
    fs::create_directories(emblemsDir, ec);

    const std::vector<std::pair<const char*, std::string>> emblems = {
        {"emblem-rabbitvcs-normal.svg",
         makeBadgeSvg("#2e8b57", "<path d=\"M7 12.5l3.2 3.2L17.2 8.7\" fill=\"none\" stroke=\"#ffffff\" stroke-width=\"2.4\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>")},
        {"emblem-rabbitvcs-modified.svg",
         makeBadgeSvg("#d9534f", "<path d=\"M12 6.8v6.4M12 16.8h.01\" fill=\"none\" stroke=\"#ffffff\" stroke-width=\"2.6\" stroke-linecap=\"round\"/>")},
        {"emblem-rabbitvcs-added.svg",
         makeBadgeSvg("#2b7de9", "<path d=\"M12 7v10M7 12h10\" fill=\"none\" stroke=\"#ffffff\" stroke-width=\"2.4\" stroke-linecap=\"round\"/>")},
        {"emblem-rabbitvcs-deleted.svg",
         makeBadgeSvg("#a93226", "<path d=\"M7 12h10\" fill=\"none\" stroke=\"#ffffff\" stroke-width=\"2.5\" stroke-linecap=\"round\"/>")},
        {"emblem-rabbitvcs-complicated.svg",
         makeBadgeSvg("#e67e22", "<path d=\"M12 6.8v6.4M12 16.8h.01\" fill=\"none\" stroke=\"#ffffff\" stroke-width=\"2.6\" stroke-linecap=\"round\"/>")},
        {"emblem-rabbitvcs-ignored.svg",
         makeBadgeSvg("#7f8c8d", "<path d=\"M7.5 16.5l9-9\" fill=\"none\" stroke=\"#ffffff\" stroke-width=\"2.3\" stroke-linecap=\"round\"/>")},
        {"emblem-rabbitvcs-unversioned.svg",
         makeBadgeSvg("#6c5ce7", "<path d=\"M9.6 9.3a2.5 2.5 0 0 1 4.9.8c0 1.7-2.5 2-2.5 3.4M12 17h.01\" fill=\"none\" stroke=\"#ffffff\" stroke-width=\"2.2\" stroke-linecap=\"round\"/>")},
        {"emblem-rabbitvcs-locked.svg",
         makeBadgeSvg("#b7950b", "<rect x=\"8\" y=\"11\" width=\"8\" height=\"6\" rx=\"1\" fill=\"#ffffff\"/><path d=\"M9.5 11V9a2.5 2.5 0 0 1 5 0v2\" fill=\"none\" stroke=\"#ffffff\" stroke-width=\"1.8\"/>")}
    };

    for (const auto& [fileName, svgText] : emblems) {
        if (!writeTextFile(emblemsDir / fileName, svgText, errorMessage)) {
            return false;
        }
    }
    return true;
}

bool BridgeInstaller::stageBridgePackageToDir(
    const std::string& parentSitePackagesDir,
    std::string* errorMessage) {
    fs::path pkgRoot = fs::path(parentSitePackagesDir) / "rabbitvcs";
    if (!writeTextFile(pkgRoot / kBridgeMarkerFile, kBridgeVersionTag, errorMessage)) return false;
    if (!writeTextFile(pkgRoot / "__init__.py", kPyRootInit, errorMessage)) return false;
    if (!writeTextFile(pkgRoot / "util" / "__init__.py", "# dcgit bridge util\n", errorMessage)) return false;
    if (!writeTextFile(pkgRoot / "util" / "contextmenuitems.py", kPyContextMenuItems, errorMessage)) return false;
    if (!writeTextFile(pkgRoot / "util" / "contextmenu.py", kPyContextMenu, errorMessage)) return false;
    if (!writeTextFile(pkgRoot / "services" / "__init__.py", "# dcgit bridge services\n", errorMessage)) return false;
    if (!writeTextFile(pkgRoot / "services" / "checkerservice.py", kPyCheckerService, errorMessage)) return false;
    return true;
}

bool BridgeInstaller::applyIntegration(
    DcGitConfig& config,
    const std::string& configFilePath,
    const std::string& helperBinaryPath,
    std::string* statusMessage) {
    config.helperBinaryPath = helperBinaryPath;
    std::string saveErr;
    if (!config.saveToFile(configFilePath, &saveErr)) {
        if (statusMessage) *statusMessage = saveErr;
        return false;
    }

    std::string dcConfigDir = fs::path(configFilePath).parent_path().string();
    std::string extStatus;
    if (!DcGitConfig::applyExtAssocMode(dcConfigDir, helperBinaryPath, config.contextMenuMode, &extStatus)) {
        if (statusMessage) *statusMessage = extStatus;
        return false;
    }

    if (config.contextMenuMode != ContextMenuMode::InlineRabbitVcs) {
        stopRunningCheckerDaemonQuietly();
        if (statusMessage) {
            if (config.contextMenuMode == ContextMenuMode::None) {
                *statusMessage = "Context menu integration set to Manual/Disabled (hotkey, toolbar, and \\\\\\Git\\ remain available).";
            } else {
                *statusMessage = extStatus;
            }
        }
        return true;
    }

    // Mode 3: InlineRabbitVcs
    std::string emblemErr;
    if (!installUserHicolorEmblems(&emblemErr)) {
        if (statusMessage) *statusMessage = emblemErr;
        return false;
    }

    std::string siteDir;
    BridgeInstallState currentState = inspectSystemBridgeState(&siteDir);
    if (siteDir.empty()) {
        if (statusMessage) {
            *statusMessage = "Could not locate system Python 3 site-packages directory.";
        }
        return false;
    }
    if (currentState == BridgeInstallState::ConflictingRabbitVcsInstalled) {
        if (statusMessage) {
            *statusMessage = "An existing non-dcgit RabbitVCS package is installed at " +
                             siteDir + "/rabbitvcs. Uninstall RabbitVCS first to use Mode 3.";
        }
        return false;
    }

    // Check if installed files already match byte-for-byte so we skip unnecessary pkexec prompts
    char stageTemplate[] = "/tmp/dcgit_bridge_stage_XXXXXX";
    char* stageDirPtr = mkdtemp(stageTemplate);
    if (!stageDirPtr) {
        if (statusMessage) *statusMessage = "Failed to create temporary staging directory in /tmp.";
        return false;
    }
    fs::path stageRoot(stageDirPtr);
    std::string stageErr;
    if (!stageBridgePackageToDir(stageRoot.string(), &stageErr)) {
        std::error_code ec;
        fs::remove_all(stageRoot, ec);
        if (statusMessage) *statusMessage = stageErr;
        return false;
    }

    bool alreadyUpToDate = (currentState == BridgeInstallState::DcGitBridgeInstalled);
    const std::vector<std::string> relFiles = {
        kBridgeMarkerFile,
        "__init__.py",
        "util/__init__.py",
        "util/contextmenuitems.py",
        "util/contextmenu.py",
        "services/__init__.py",
        "services/checkerservice.py"
    };
    if (alreadyUpToDate) {
        for (const auto& rel : relFiles) {
            if (readTextFile(fs::path(siteDir) / "rabbitvcs" / rel) !=
                readTextFile(stageRoot / "rabbitvcs" / rel)) {
                alreadyUpToDate = false;
                break;
            }
        }
    }

    if (!alreadyUpToDate) {
        fs::path destRabbit = fs::path(siteDir) / "rabbitvcs";
        ProcessResult pkRes = GitProcess::runCapture(
            "",
            {"pkexec", "cp", "-rT", (stageRoot / "rabbitvcs").string(), destRabbit.string()});
        std::error_code ec;
        fs::remove_all(stageRoot, ec);
        if (!pkRes.succeeded()) {
            if (statusMessage) {
                *statusMessage = "System bridge installation cancelled or failed: " + pkRes.standardError;
            }
            return false;
        }
    } else {
        std::error_code ec;
        fs::remove_all(stageRoot, ec);
    }

    // Restart checker daemon so latest settings take effect immediately
    stopRunningCheckerDaemonQuietly();
    GitProcess::runCapture("", {"python3", "-c", "import rabbitvcs.services.checkerservice as c; c.start()"});

    if (statusMessage) {
        *statusMessage = "Mode 3 (Main Right-Click Nested Submenus) active in " + siteDir +
                         "/rabbitvcs. Restart Double Commander if this is the first time enabling Mode 3.";
    }
    return true;
}

bool BridgeInstaller::uninstallSystemBridgeWithPkexec(std::string* statusMessage) {
    std::string siteDir;
    BridgeInstallState state = inspectSystemBridgeState(&siteDir);
    if (state == BridgeInstallState::NotInstalled) {
        if (statusMessage) *statusMessage = "System bridge is not currently installed.";
        return true;
    }
    if (state == BridgeInstallState::ConflictingRabbitVcsInstalled) {
        if (statusMessage) {
            *statusMessage = "Refusing to remove " + siteDir + "/rabbitvcs because it was not installed by dcgit.";
        }
        return false;
    }

    stopRunningCheckerDaemonQuietly();
    fs::path targetDir = fs::path(siteDir) / "rabbitvcs";
    ProcessResult pkRes = GitProcess::runCapture("", {"pkexec", "rm", "-rf", targetDir.string()});
    if (!pkRes.succeeded()) {
        if (statusMessage) {
            *statusMessage = "Failed or cancelled removing " + targetDir.string() + ": " + pkRes.standardError;
        }
        return false;
    }
    if (statusMessage) {
        *statusMessage = "Removed dcgit system bridge from " + targetDir.string() + ".";
    }
    return true;
}

std::string BridgeInstaller::describeCurrentIntegrationStatus(
    const DcGitConfig& config,
    const std::string& configFilePath) {
    std::string siteDir;
    BridgeInstallState bridgeState = inspectSystemBridgeState(&siteDir);

    std::error_code ec;
    fs::path extAssoc = fs::path(configFilePath).parent_path() / "extassoc.xml";
    std::string extXml = readTextFile(extAssoc);
    bool hasExtAssoc = (extXml.find("<Name>Git (dcgit)</Name>") != std::string::npos);

    std::ostringstream desc;
    desc << "Selected mode: " << DcGitConfig::modeToString(config.contextMenuMode) << " | ";
    desc << "extassoc.xml: " << (hasExtAssoc ? "installed" : "clean") << " | ";
    desc << "System uRabbitVCS bridge: ";
    if (bridgeState == BridgeInstallState::DcGitBridgeInstalled) {
        desc << "installed (" << siteDir << "/rabbitvcs)";
    } else if (bridgeState == BridgeInstallState::ConflictingRabbitVcsInstalled) {
        desc << "external RabbitVCS present";
    } else {
        desc << "not installed";
    }
    return desc.str();
}

} // namespace dcgit
