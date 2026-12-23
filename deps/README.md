# Paperly 1.0.0 dependency inventory

Paperly itself is under the MIT License. The components below keep their own licenses.

The Phase 8 installer uses Inno Setup 6.4.3 at build time. The editor and export dependencies remain at the Phase 6 pins below. The setup package includes the notices alongside the runtime. No compiler, Python or separate font installation is needed to run Paperly.

SQLite 3.53.4 is distributed here as the unmodified public-domain amalgamation. Its SHA-256 is `1e71ddf93849c6a6ecf58b827c0692073d2dd7ee40196158068f7b29f422e87d` and its upstream SHA3-256 is `628a44cfe82c66aed1ccbbe85a562d2e33ebe64b3288981ed76285612227934e`. CMake checks SHA-256 before extraction. [SQLite amalgamation archive](https://www.sqlite.org/2026/sqlite-amalgamation-3530400.zip)

SQLite is statically linked with `SQLITE_ENABLE_FTS5` and `SQLITE_OMIT_LOAD_EXTENSION`. Ctrl+F searches the current note through Windows Rich Edit. Ctrl+Shift+F searches indexed titles and paragraphs using FTS5 with the Unicode tokenizer. Literal mode scans the stored text. The editor uses installed Windows fonts. Only the export helpers use bundled font files. See the [SQLite copyright notice](https://www.sqlite.org/copyright.html).

Phase 5 uses Windows User32 and GDI for a temporary child window, a single viewport bitmap and alpha blending. Kernel32 provides one-shot waitable timers. Motion adds no third-party runtime. The SQLite pin and v5 database schema are unchanged from Phase 4.

## Phase 6 export runtime

The offline build verifies `deps/export-x64.zip` against SHA-256 `5c4bf0ec40dfbe12d90a5d0361654ca1af32496d8e8cc4b8ec757cc0575bd390`. It includes x64 import libraries, headers, export definitions and the app-local runtime. The package ships only the runtime and helpers. See `export/licenses/sources.txt` for individual MSYS2 UCRT64 package URLs and hashes and the PDFium DLL hash. Component license files are in `export/licenses`. The original MSYS2 build recipes are in [MINGW-packages](https://github.com/msys2/MINGW-packages).

- `txt.exe` links SQLite and uses no layout or ZIP runtime.
- `pdf.exe` uses Pango 1.59.0, Cairo 1.18.6, HarfBuzz 15.2.0, FreeType 2.15.0 and Fontconfig 2.18.4. It loads PDFium 159.0.8149.0 from the [pypdfium2 5.15.2 Windows x64 wheel](https://pypi.org/project/pypdfium2/5.15.2/) by absolute path for actual-page previews. These libraries remain outside Paperly.exe.
- `epub.exe` uses libzip 1.12.1 with stored mimetype and deflated content. EPUBCheck, Java, MuPDF and Python are verification tools only.
- `export/fonts.sha256` lists file hashes for the bundled [Google Fonts](https://github.com/google/fonts/tree/main/ofl) families and their individual OFL notices in `export/fonts`. Kalam Regular is the optional handwriting face. Noto Sans, Noto Sans Mono, Noto Sans Arabic, Noto Sans Hebrew, Noto Sans Devanagari and monochrome Noto Emoji provide PDF text, code and script fallback. PDF embeds subsets from these files. EPUB optionally carries Kalam Regular and its OFL notice. No system font is copied or installed.
