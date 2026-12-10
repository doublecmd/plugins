#!/usr/bin/env python3
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile


def load_dc_rabbit_script(script_path):
    spec = importlib.util.spec_from_file_location("dc_rabbit_vcs", script_path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main():
    if len(sys.argv) < 2:
        print("Usage: test_bridge.py <path/to/dcgit_qt6>")
        return 1

    helper_bin = os.path.abspath(sys.argv[1])
    dc_script = "/usr/lib/doublecmd/scripts/rabbit-vcs.py"
    if not os.path.isfile(dc_script):
        dc_script = "/home/pplupo/repos/doublecmd/scripts/rabbit-vcs.py"

    tmp_root = tempfile.mkdtemp(prefix="dcgit_bridge_test_")
    try:
        site_dir = os.path.join(tmp_root, "site")
        xdg_cfg = os.path.join(tmp_root, "xdg")
        dc_cfg = os.path.join(xdg_cfg, "doublecmd")
        repo_dir = os.path.join(tmp_root, "repo")
        os.makedirs(dc_cfg, exist_ok=True)
        os.makedirs(repo_dir, exist_ok=True)

        # Stage rabbitvcs Python bridge via helper CLI
        subprocess.run([helper_bin, "--stage-bridge", site_dir], check=True)
        sys.path.insert(0, site_dir)
        os.environ["XDG_CONFIG_HOME"] = xdg_cfg

        # Create real git repo with clean, dirty, untracked, and ignored files
        subprocess.run(["git", "init", "-b", "main"], cwd=repo_dir, check=True, stdout=subprocess.DEVNULL)
        subprocess.run(["git", "config", "user.email", "t@e.com"], cwd=repo_dir, check=True)
        subprocess.run(["git", "config", "user.name", "Test"], cwd=repo_dir, check=True)
        subprocess.run(["git", "config", "commit.gpgsign", "false"], cwd=repo_dir, check=True)

        clean_file = os.path.join(repo_dir, "clean.txt")
        dirty_file = os.path.join(repo_dir, "dirty.txt")
        ignored_file = os.path.join(repo_dir, "build.log")
        untracked_file = os.path.join(repo_dir, "new.txt")
        gitignore = os.path.join(repo_dir, ".gitignore")

        for p, txt in ((clean_file, "ok\n"), (dirty_file, "v1\n"), (gitignore, "*.log\n")):
            with open(p, "w", encoding="utf-8") as f:
                f.write(txt)

        subprocess.run(["git", "add", "."], cwd=repo_dir, check=True)
        subprocess.run(["git", "commit", "-m", "init"], cwd=repo_dir, check=True, stdout=subprocess.DEVNULL)

        with open(dirty_file, "w", encoding="utf-8") as f:
            f.write("v2 modified\n")
        with open(ignored_file, "w", encoding="utf-8") as f:
            f.write("ignored\n")
        with open(untracked_file, "w", encoding="utf-8") as f:
            f.write("untracked\n")

        ini_path = os.path.join(dc_cfg, "dcgit.ini")
        with open(ini_path, "w", encoding="utf-8") as f:
            f.write(
                "[Integration]\n"
                "menu_mode=inline_rabbitvcs\n"
                "enable_emblems=true\n"
                f"helper_binary={helper_bin}\n"
            )

        import rabbitvcs
        assert rabbitvcs.package_version() in ("0.16.0", "0.19.0")

        dc_mod = load_dc_rabbit_script(dc_script)
        ctx = dc_mod.GetContextMenu([dirty_file])
        menu = ctx.GetMenu()
        labels = [item.label for item in menu]

        # Must start with separator, promoted Git Diff & Git Commit..., then Git (...) nested submenu
        assert labels[0] == "-", f"Unexpected top labels: {labels}"
        assert "Git Diff" in labels, f"Expected promoted Git Diff in {labels}"
        assert "Git Commit..." in labels, f"Expected promoted Git Commit... in {labels}"

        git_submenus = [item for item in menu if item.label.startswith("Git (")]
        assert len(git_submenus) == 1, f"Expected 1 Git submenu, got {labels}"
        sub_labels = [sub.label for sub in git_submenus[0].menu]
        assert "Show Log" in sub_labels
        assert "Revert (Discard Changes)..." in sub_labels
        assert "Add to Ignore List" in sub_labels
        ignore_item = [sub for sub in git_submenus[0].menu if sub.label == "Add to Ignore List"][0]
        assert len(ignore_item.menu) >= 3

        # Verify status cache for file emblems
        from rabbitvcs.services.checkerservice import _RepoStatusCache, _decode_dbus_path
        cache = _RepoStatusCache()
        assert cache.check_path(clean_file) == "normal"
        assert cache.check_path(dirty_file) == "modified"
        assert cache.check_path(repo_dir) == "modified"
        assert cache.check_path(untracked_file) == "unversioned"
        assert cache.check_path(ignored_file) == "ignored"
        assert cache.check_path("/tmp") == "unknown"
        assert _decode_dbus_path([ord(c) for c in dirty_file]) == dirty_file

        # Verify switching mode in dcgit.ini immediately disables inline menu & emblems without root
        with open(ini_path, "w", encoding="utf-8") as f:
            f.write(
                "[Integration]\n"
                "menu_mode=actions_subitems\n"
                "enable_emblems=true\n"
                f"helper_binary={helper_bin}\n"
            )
        os.utime(ini_path, (os.path.getmtime(ini_path) + 5, os.path.getmtime(ini_path) + 5))

        disabled_menu = dc_mod.GetContextMenu([dirty_file]).GetMenu()
        assert disabled_menu == [], f"Expected empty menu when mode != inline_rabbitvcs, got {disabled_menu}"

        cache2 = _RepoStatusCache()
        assert cache2.check_path(dirty_file) == "unknown"

        print("All rabbit-vcs.py bridge & status emblem tests passed!")
        return 0
    finally:
        shutil.rmtree(tmp_root, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
