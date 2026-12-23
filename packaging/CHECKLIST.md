# Paperly release checklist

## 0.9.0 beta 1

An unsigned beta for people who want to try it. The final 0.9.0 still needs everything under 0.8.0 below. Build and check it from the repository root, with fresh output folders:

```powershell
./packaging/Build-Release.ps1 -Output out/0.9.0-beta.1-x64
$env:PYTHONPATH = 'out/export-tools/python'
python tests/release.py out/0.9.0-beta.1-x64 out/0.9.0-beta.1-x64/stage out/beta-check/release
python tests/release_beta.py out/0.9.0-beta.1-x64/Paperly-0.9.0-beta.1-x64-Setup.exe out/phase-eight-x64/stage out/beta-check/beta
python tests/release_upgrade.py out/0.9.0-beta.1-x64/stage/Paperly.exe out/phase-eight-x64/stage/Paperly.exe out/beta-check/legacy
```

`release_beta.py` covers the interface choice in Setup and the upgrade from a 0.8.0 library. The other two are described below.

## 0.8.0

**18 December 2026 · Internal x64 candidate · Hold public release**

The [package manifest](../out/phase-eight-x64/SHA256SUMS.txt) identifies the unsigned files. See the [user guide](README.md#recover-after-reinstall-or-transfer), [changes](RELEASE-NOTES.md), [inventory](../deps/README.md) and [local measurements](../PROGRESS.md#phase-eight). Keep this record with the final signed hashes and test logs. A rebuild requires a new record.

## Reproduce locally

Use Windows x64, GCC 16.2 with MinGW, Ninja, CMake 4.4.4, Inno Setup 6.4.3 and Python 3.13 with the project test dependencies. Run from the repository root. Supply fresh build, package and evidence directories for repetitions. The packaging script accepts -CMake and -Compiler paths.

```powershell
cmake -S . -B out/phase-eight-gcc-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/phase-eight-gcc-release -j 4
ctest --test-dir out/phase-eight-gcc-release --output-on-failure
./packaging/Build-Release.ps1 -Output out/repeat-package
$env:PYTHONPATH = 'out/export-tools/python'
python tests/release.py out/repeat-package out/phase-six-x64 out/repeat-check
python tests/release_upgrade.py 'out/repeat-check/installed app/Paperly.exe' out/phase-six-x64/Paperly.exe out/repeat-check/legacy
python tests/capture.py 'out/repeat-check/installed app/Paperly.exe' out/repeat-check/warm --cycles 30 --idle-seconds 30
```

Stop on any failed command. The first Python test installs the previous stage into a new directory, seeds a synthetic library and launches Setup with /PaperlyLab=1 and a private /DIR. This redirects shortcuts and suppresses Installed apps registration. It exercises both menu commands for library backup and restore and keeps a reinstalled test copy for inspection. The second test blocks the backup destination, retries and simulates a future database version. Its failed-startup processes are terminated deliberately.

## Compatibility matrix

| Environment or transition | Result and evidence required |
|---|---|
| Windows 11 Home x64 build 26300, isolated profile | Local package test. Check hashes, both shortcut arguments, upgrade, uninstall and reinstall in [the log](../out/phase-eight-verified.log). |
| Phase 6 v5 to 0.8.0 v5 | Compare all notebook, note, block and annotation rows across upgrade and restore. |
| v1 to v5 and simulated v6 | [Legacy test](../out/phase-eight-verified/legacy.log). Check blocked migration and preserved source, verified backup and rejection of unknown version. |
| v2, v3 and v4 | Repeat on retained real fixtures before release. Retain each versioned backup and verify the recovery picker. |
| Clean offline standard account | Pending. Disconnect networking before running Setup without lab flags. Verify no elevation, Installed apps entry, real Start shortcuts, first save and all three exports. |
| Missing optional fonts, alternate IME, high contrast | Pending. Check legibility, composition, selection, saved Unicode, print preview and keyboard focus. |
| Occupied shortcut, disconnected display | Pending on signed build. Hold the hotkey in another app, launch Quick Note from Start, save, quit, remove the secondary display and reopen on the primary. |
| Physical reference system | Pending. Repeat [efficiency and accessibility checks](../Paperly-Architecture.md#section-29) on the exact release. |

## Release decision

- [ ] Resolve every open Phase 7 gate and review critical failures against the [acceptance matrix](../Paperly-Architecture.md#section-31). Record Windows build, device, DPI, workload and release hash with each result.
- [ ] Use the approved publisher identity. Pass -SignCommand to Build-Release.ps1 with the configured Inno SignTool command containing the literal $f file placeholder. Use timestamping. Setup signs the uninstaller and installer. Inspect both signatures and publisher names. Never store signing credentials in the repository.
- [ ] Verify the signed installer hash with Get-FileHash against the approved manifest. Run both automated scripts again, then complete every pending compatibility row without lab flags. Check quit releases the hotkey and stops all export helpers.
- [ ] On a clean machine restore from an external snapshot. Compare notebook order, counts, text hashes and annotations. Recheck keyboard navigation, capture, TXT, PDF and EPUB. Uninstall and verify binaries and links disappear while library and preferences survive. Test the guide's optional deletion only with disposable data and explicit path confirmation.
- [ ] Observe independent testers without coaching. Give each the three tasks below. Record anonymous run ID, duration, completion and failure step only. Do not capture note text or screenshots.
- [ ] Archive signed hashes, notices, benchmark evidence and the release decision. Keep publication separate.

| Unassisted task | Acceptance | Time / blocker |
|---|---|---|
| Save a pasted address | Reopen and find the address | Pending |
| Write prose and code, then copy the code back | Code and whitespace survive | Pending |
| Export a notebook for print and Kindle | PDF prints legibly and EPUB opens through the Kindle workflow | Pending |
