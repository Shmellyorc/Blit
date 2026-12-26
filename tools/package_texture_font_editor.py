"""Publish the Texture Font Editor into a staged SDK."""

import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile

from stage_runtime import TARGETS


def comparison_path(path):
    # A Windows share can be reported with or without the extended UNC prefix.
    unc_prefix = "\\\\?\\UNC\\"
    if path.drive.casefold().startswith(unc_prefix.casefold()):
        return Path("\\\\" + str(path)[len(unc_prefix):])
    return path


def install(sdk, target, runtime):
    source = Path(__file__).resolve().with_name("texture-font-editor")
    windows = target.startswith("windows-")
    macos = target == "macos-universal"
    compiler = sdk / "bin" / ("blit.exe" if windows else "blit")
    suffix = ".cmd" if windows else ""
    launcher = sdk / "bin" / f"fontedit{suffix}"
    alias = launcher.with_name(f"texture-font-editor{suffix}")
    destination = sdk / "share" / "blit" / "texture-font-editor"
    if not compiler.is_file():
        raise ValueError(f"SDK compiler is missing at {compiler}")
    if any(os.path.lexists(path) for path in (launcher, alias, destination)):
        raise FileExistsError("The staged SDK already contains the Texture Font Editor")
    destination.parent.mkdir(parents=True, exist_ok=True)

    environment = os.environ.copy()
    environment.pop("BLIT_PACKAGE_KEY", None)
    if runtime is None:
        qualified = sdk / "share" / "blit" / "qualified-targets"
        if (qualified / target / "runtime.json").is_file():
            runtime = qualified
        else:
            runtime = sdk / "share" / "blit" / "targets"
    environment["BLIT_RUNTIME_DIR"] = str(runtime.resolve())
    with tempfile.TemporaryDirectory(prefix=".texture-font-editor-", dir=destination.parent) as directory:
        work = Path(directory)
        project = work / "project"
        shutil.copytree(source, project, ignore=shutil.ignore_patterns("build", "*.test.bl"))
        result = subprocess.run(
            [compiler, "build", "--backend", "vm", "--target", target],
            cwd=project, env=environment, check=True, stdout=subprocess.PIPE, text=True,
        )
        reported = result.stdout.strip().splitlines()
        if not reported:
            raise ValueError("The publishing command did not report an output path")
        output = Path(reported[-1]).resolve()
        if not comparison_path(output).is_relative_to(comparison_path(project.resolve())):
            raise ValueError(f"Unexpected publishing output at {output}")
        if macos:
            if not output.is_dir() or output.suffix != ".app":
                raise ValueError(f"Expected a published app bundle at {output}")
            executable = Path(output.name, "Contents", "MacOS", f"game-{output.stem}")
        else:
            if not output.is_file():
                raise ValueError(f"Expected a published executable at {output}")
            executable = Path(output.name)

        bundle = output.parent
        if not (bundle / executable).is_file():
            raise ValueError(f"The published editor is missing its executable {executable}")
        staged = work / launcher.name
        staged_alias = work / alias.name
        relative = os.path.relpath(destination / executable, start=launcher.parent)
        if windows:
            relative = relative.replace("/", "\\")
            command = (
                '@echo off\r\n'
                'if "%~1"=="" (\r\n'
                f'    "%~dp0{relative}"\r\n'
                ') else (\r\n'
                f'    "%~dp0{relative}" "%~f1"\r\n'
                ')\r\n'
            ).encode("ascii")
            staged.write_bytes(command)
            staged_alias.write_bytes(command)
        else:
            # Resolve PATH symlinks without changing the caller's working directory.
            staged.write_text(f"""#!/bin/sh
launcher=$0
case "$launcher" in /*) ;; *) launcher=$PWD/$launcher ;; esac
while [ -L "$launcher" ]; do
    target=$(readlink "$launcher") || exit 1
    case "$target" in /*) launcher=$target ;; *) launcher=${{launcher%/*}}/$target ;; esac
done
case "${{1-}}" in
    ""|/*) ;;
    *) caller=$(pwd -P) || exit 1
       file=$caller/$1
       shift
       set -- "$file" "$@" ;;
esac
exec "${{launcher%/*}}/"{shlex.quote(relative)} "$@"
""", encoding="utf-8")
            staged.chmod(0o755)
            staged_alias.symlink_to(launcher.name)

        bundle.rename(destination)
        try:
            staged.rename(launcher)
            try:
                staged_alias.rename(alias)
            except OSError:
                launcher.unlink()
                raise
        except OSError:
            destination.rename(bundle)
            raise
    return launcher


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", required=True, type=Path)
    parser.add_argument("--target", required=True, choices=TARGETS)
    parser.add_argument("--runtime", type=Path, help="directory containing the qualified target")
    args = parser.parse_args()
    try:
        print(install(args.sdk.resolve(), args.target, args.runtime))
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
