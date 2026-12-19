@echo off
title Paperly - Claude Code (UI/UX rebuild)
cd /d "%~dp0"
set "P=Read docs/UI-REBUILD.md plus HANDOFF.md and Paperly-Architecture.md sections 13-15. Start the UI/UX rebuild: if Phase U0 (Foundations) is not done yet, do U0 on branch ui/u0-foundations; if U0 is already done (check TODO.md, PROGRESS.md and out/ui-u0-evidence), do Phase U1 on branch ui/u1-titlebar instead. Keep chrome=classic working. Change only UI/UX, do not touch the store, export or engineering logic. First give me a plan: files to change, new files, tests to add, risks. Wait for my OK. Then build it, run tests/verify_x64.py and the phase exit checks, and write evidence to out/ui-uN-evidence/. Do not add WinUI, XAML Islands, WebView2 or any new runtime. Native controls with custom draw only."
claude --help 2>nul | findstr /C:"--effort" >nul
if errorlevel 1 goto noeffort
claude --model claude-opus-5-5 --effort high "%P%"
goto end
:noeffort
echo [Note] This Claude Code version has no --effort flag. Inside Claude Code type /model and set effort to High.
claude --model claude-opus-5-5 "%P%"
:end
pause
