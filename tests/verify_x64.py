"""Build and test the Windows x64 app in isolated output directories."""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]


def verify_machine(executable):
    with executable.open("rb") as binary:
        binary.seek(0x3C)
        binary.seek(struct.unpack("<I", binary.read(4))[0])
        if binary.read(6) != b"PE\0\0\x64\x86":
            raise SystemExit(f"Expected an AMD64 executable at {executable}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tools", type=Path, default=ROOT / "out" / "DevTools")
    parser.add_argument("--prefix", default="phase-eight",
                        help="Build directories are out/<prefix>-<compiler>-<config>, so phases keep their own evidence")
    parser.add_argument("--qualify-editor", action="store_true",
                        help="Measure five-minute idle, typing and activation, and capture native editor proofs on Release")
    parser.add_argument("--config", choices=("Debug", "Release"), action="append",
                        help="Run only this configuration. Both by default")
    args = parser.parse_args()
    tools = args.tools.resolve()
    bins = [tools / "ninja", *tools.glob("cmake-*/bin"), tools / "winlibs/mingw64/bin"]
    os.environ["PATH"] = os.pathsep.join([*(str(p) for p in bins if p.is_dir()), os.environ["PATH"]])
    compiler = []
    if shutil.which("cl"):
        family = "msvc"
        compiler = ["-DCMAKE_C_COMPILER=cl", "-DCMAKE_CXX_COMPILER=cl"]
    else:
        family = "gcc"
        gcc = shutil.which("gcc")
        gxx = shutil.which("g++")
        for tool in (gcc, gxx):
            if not tool or not subprocess.check_output([tool, "-dumpmachine"], text=True).startswith("x86_64"):
                raise SystemExit(f"No accessible x64 compiler. Found {tool}. Use --tools or an x64 MSVC shell.")
        compiler = [f"-DCMAKE_C_COMPILER={gcc}", f"-DCMAKE_CXX_COMPILER={gxx}"]
    for tool in ("cmake", "ctest", "ninja"):
        if not shutil.which(tool):
            raise SystemExit(f"Missing {tool} on PATH or under {tools}")

    for config in args.config or ("Debug", "Release"):
        build = ROOT / "out" / f"{args.prefix}-{family}-{config.lower()}"
        evidence = build / "evidence"
        evidence.mkdir(parents=True, exist_ok=True)
        with (evidence / "results.log").open("w", encoding="utf-8") as log:
            def run(*command):
                print(*command, flush=True)
                print(*command, file=log, flush=True)
                subprocess.run(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT, check=True)

            run("cmake", "-S", ROOT, "-B", build, "-G", "Ninja",
                f"-DCMAKE_BUILD_TYPE={config}", "-DBUILD_TESTING=ON", *compiler)
            run("cmake", "--build", build)
            exe = build / "src/win/Paperly.exe"
            verify_machine(exe)
            for fmt in ('txt', 'pdf', 'epub'):
                verify_machine(exe.parent / 'export' / (fmt + '.exe'))
            print(hashlib.sha256(exe.read_bytes()).hexdigest(), file=log)
            qualify = args.qualify_editor and config == "Release"
            if qualify:
                os.environ["PAPERLY_PROOF_DIRECTORY"] = str(evidence / "proofs")
            run("ctest", "--test-dir", build, "--output-on-failure", "--no-tests=error")
            run(sys.executable, ROOT / "tests/export_ui.py", exe, evidence / "export")
            run(sys.executable, ROOT / "tests/export_edges.py", exe, evidence / "export-edges")
            run(sys.executable, ROOT / "tests/library_ui.py", exe, evidence / "library", "journey")
            if config == "Release":
                run(sys.executable, ROOT / "tests/library_ui.py", exe, evidence / "library", "benchmark")
            run(sys.executable, ROOT / "tests/motion_ui.py", exe, evidence / "motion")
            # UI rebuild journeys: chrome=classic stays the default; these switch the profile to chrome=new.
            run(sys.executable, ROOT / "tests/ui_foundations.py", exe, evidence / "ui-foundations")
            ui = ["journey", "benchmark", "quick"] if config == "Release" else ["journey"]
            run(sys.executable, ROOT / "tests/ui_palette.py", exe, evidence / "ui-palette", *ui)
            run(sys.executable, ROOT / "tests/ui_library.py", exe, evidence / "ui-library", *ui[:2])
            run(sys.executable, ROOT / "tests/ui_editor.py", exe, evidence / "ui-editor", *ui[:2])
            run(sys.executable, ROOT / "tests/ui_paste.py", exe, evidence / "ui-paste")
            run(sys.executable, ROOT / "tests/ui_copy.py", exe, evidence / "ui-copy")
            run(sys.executable, ROOT / "tests/ui_tasks.py", exe, evidence / "ui-tasks")
            run(sys.executable, ROOT / "tests/ui_links.py", exe, evidence / "ui-links")
            run(sys.executable, ROOT / "tests/ui_pin.py", exe, evidence / "ui-pin")
            run(sys.executable, ROOT / "tests/ui_sort.py", exe, evidence / "ui-sort")
            run(sys.executable, ROOT / "tests/ui_trail.py", exe, evidence / "ui-trail")
            run(sys.executable, ROOT / "tests/ui_versions.py", exe, evidence / "ui-versions")
            run(sys.executable, ROOT / "tests/ui_backup.py", exe, evidence / "ui-backup")
            run(sys.executable, ROOT / "tests/ui_undo.py", exe, evidence / "ui-undo")
            run(sys.executable, ROOT / "tests/ui_banner.py", exe, evidence / "ui-banner")
            run(sys.executable, ROOT / "tests/ui_empty.py", exe, evidence / "ui-empty")
            run(sys.executable, ROOT / "tests/ui_welcome.py", exe, evidence / "ui-welcome")
            run(sys.executable, ROOT / "tests/ui_keys.py", exe, evidence / "ui-keys")
            run(sys.executable, ROOT / "tests/ui_quick.py", exe, evidence / "ui-quick")
            if config == "Release":
                run(sys.executable, ROOT / "tests/ui_backup.py", exe, evidence / "ui-backup-speed", "benchmark")
            run(sys.executable, ROOT / "tests/ui_sheets.py", exe, evidence / "ui-sheets", "journey", "screens")
            run(sys.executable, ROOT / "tests/ui_study.py", exe, evidence / "ui-study", "journey", "failures", "covers", "session", "screens")
            modes = ["surface", "session", "durability", "hotkey", "recovery", "large-note", "capture"]
            if qualify:
                modes.append("performance")
            for mode in modes:
                idle = "300" if qualify else "30"
                flags = ["--cycles", "100", "--idle-seconds", idle] if mode == "capture" else [f"--{mode}-only"]
                run(sys.executable, ROOT / "tests/capture.py", exe, evidence / mode, *flags)
    print("Automated x64 checks passed. Record IME, accessibility and DPI checks separately.")


if __name__ == "__main__":
    main()
