"""Exercise the installed SDK in isolated editor profiles on Linux."""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def check(sdk, plugins, root):
    tests = Path(__file__).resolve().parents[2] / "tests/editors"
    editors = sdk / "share/blit/editors"
    env = dict(os.environ, BLIT_EDITOR_REPO=str(editors.parent), BLIT_EDITOR_SDK=str(sdk / "bin"),
               PATH=f"{sdk / 'bin'}:{os.environ['PATH']}", BLIT_VIM_LSP=str(plugins / "vim-lsp"),
               BLIT_NVIM_DAP=str(plugins / "nvim-dap"), BLIT_VIMSPECTOR=str(root / "vimspector"),
               DBUS_SESSION_BUS_ADDRESS="unix:path=/run/no-bus", DBUS_SYSTEM_BUS_ADDRESS="unix:path=/run/no-bus",
               GSETTINGS_BACKEND="memory", GTK_USE_PORTAL="0", NO_AT_BRIDGE="1")

    def run(name, marker, *command):
        profile = root / name
        fixture = profile / "fixture"
        shutil.copytree(tests / "fixtures", fixture)
        shutil.copyfile(editors / "vimspector/blit.json", fixture / ".vimspector.json")
        paths = {k: str(profile / k) for k in ("HOME", "XDG_CONFIG_HOME", "XDG_STATE_HOME",
                                               "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR")}
        for directory in paths.values():
            Path(directory).mkdir(mode=0o700)
        result = subprocess.run(command, cwd=fixture, env={**env, **paths}, timeout=90,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        if result.returncode or marker not in result.stdout:
            raise RuntimeError(f"{name} exited with {result.returncode}\n{result.stdout[-2000:]}")
        print(marker, flush=True)

    vim = ["vim.nox", "-Nu", "NONE", "-n", "-i", "NONE", "-es", "-S"]
    run("vim", "Blit Vim language integration verified", *vim, tests / "vim.vim")
    run("neovim", "Blit Neovim language and debugger integration verified",
        "nvim", "--headless", "-u", "NONE", "-n", "-i", "NONE", "-l", tests / "neovim.lua")

    # Apply the unnamed-buffer workaround from the editor guide to a disposable copy.
    plugin = shutil.copytree(plugins / "vimspector", root / "vimspector", ignore=shutil.ignore_patterns(".git"))
    script = plugin / "plugin/vimspector.vim"
    source = script.read_text()
    original = "vimspector#OnBufferCreated( expand( '<afile>' ) )"
    if source.count(original) != 1:
        raise ValueError("Unexpected Vimspector buffer handler")
    script.write_text(source.replace(original, "vimspector#OnBufferCreated( bufname( str2nr( expand( '<abuf>' ) ) ) )"))
    run("debug", "Blit Vimspector debug integration verified", *vim, tests / "vimspector.vim")

    extension = shutil.copytree(editors / "vscode", root / "extension")
    subprocess.run(["npm", "ci", "--ignore-scripts", "--no-audit", "--no-fund"], cwd=extension, check=True)
    run("code", "Blit VS Code language and debugger integration verified", "/usr/share/code/code",
        f"--user-data-dir={root / 'user'}", f"--extensions-dir={root / 'extensions'}",
        "--ozone-platform=x11", "--disable-gpu", "--password-store=basic", "--disable-background-networking",
        "--disable-updates", "--disable-telemetry", "--disable-workspace-trust", "--skip-welcome",
        "--skip-release-notes", "--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost",
        f"--extensionDevelopmentPath={extension}", f"--extensionTestsPath={tests / 'vscode.cjs'}",
        root / "code/fixture")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="blit-editors-") as temporary:
        check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(temporary))
