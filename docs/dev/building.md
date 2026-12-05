# Building CamAwesome

## Toolchains

| | Windows | Linux (native or WSL2) |
|---|---|---|
| Compiler | MSVC from Visual Studio 2022 or 2026 (C++ x64 tools) | GCC 13+ or Clang 18+ |
| CMake | 3.28+ (Visual Studio bundles one) | 3.28+ (`apt install cmake` on Ubuntu 24.04) |
| Generator | Ninja (Visual Studio bundles one) | `ninja-build` |
| Qt | 6.8 minimum, plus Qt Shader Tools; CI pins 6.12.1. `python scripts/install-qt.py 6.12.1 win64_msvc2022_64 C:\Qt qtshadertools` | `scripts/setup-linux.sh` (runs `install-qt.py` for `linux_gcc_64`). Ubuntu's apt Qt (6.4) is too old |
| Installer | NSIS 3 (packaging only; `winget install NSIS.NSIS`) | – |

`scripts/install-qt.py` downloads the prebuilt kit from download.qt.io and checks each archive's SHA-1. It replaces aqtinstall, whose 3.3.0 release cannot read the Qt 6.12 Windows repository layout; CI uses it too (`.github/actions/install-qt`). The Qt online installer works as well but needs a Qt account.

Qt Shader Tools (`qsb`) compiles the compositor's shaders at build time. Add it to an existing kit by running `install-qt.py` again with `qtshadertools` on the end. If the kit's folder is not yours to change, `install-qt.py`'s `install()` can put the add-on in `third_party/qt-addons/<version>/<kit>` (ignored by git), which CMake also searches; there `qsb` needs Qt's Core and Gui libraries copied next to it.

Point CMake at Qt with `QT_ROOT_DIR` (the kit folder, e.g. `C:\Qt\6.12.1\msvc2022_64`). The presets pass it as `CMAKE_PREFIX_PATH`.

## Presets

| Preset | Builds |
|---|---|
| `windows-msvc-debug`, `windows-msvc-release` | Everything, Windows |
| `linux-gcc-debug`, `linux-gcc-release`, `linux-clang-debug`, `linux-clang-release` | Everything, Linux |
| `core-only` | Core, CLI and tests with the host compiler. No Qt needed |

Release presets use `RelWithDebInfo` so crash dumps resolve.

## Windows

```powershell
scripts\build.ps1 -Preset windows-msvc-debug
```

The script enters the newest Visual Studio developer shell, then configures, builds and runs tests. `-Install` stages to `build/<preset>/stage` with Qt deployed next to the executable.

## Linux through WSL2

Once, inside the distro:

```bash
bash /mnt/e/Experiments/CanAwesome/scripts/setup-linux.sh
```

Then from Windows:

```powershell
scripts\build-wsl.ps1 -Preset linux-gcc-debug
```

The script syncs the tree to `~/src/CamAwesome` inside the distro and builds there, because building on `/mnt/e` is several times slower.

WSL2 proves the Linux build compiles, links and passes unit tests. Capture runs there too, inside a headless GNOME started by `scripts/linux-test-desktop.sh`, but with a software-rendered compositor and no VA-API, so its numbers say little about real hardware: [capture-linux.md](capture-linux.md).

## FFmpeg

### Windows

Recording to a file needs an LGPL **shared** FFmpeg build. `scripts\fetch-ffmpeg.ps1` downloads the pinned build (BtbN, FFmpeg 9.1 branch, SHA-256 checked) to `third_party/ffmpeg` (git-ignored). To use another build, point `FFMPEG_ROOT` at a folder with `include`, `lib` and `bin`.

```powershell
scripts\fetch-ffmpeg.ps1
```

```powershell
scripts\build.ps1 -Preset windows-msvc-release -ConfigureArgs "-DCAMAWESOME_WITH_FFMPEG=ON"
```

### Linux

The distribution's FFmpeg (`libavcodec-dev` and friends, found with pkg-config) and `libva-dev`, both installed by `setup-linux.sh`. FFmpeg 6.1 (Ubuntu 24.04) and newer work.

```bash
cmake --preset linux-gcc-release -DCAMAWESOME_WITH_FFMPEG=ON
```

Testing capture also needs PipeWire, a portal and a compositor, which WSL2 lacks: `scripts/setup-linux-capture.sh` installs them, and `scripts/linux-test-desktop.sh` runs the bench inside a headless GNOME or sway. See [capture-linux.md](capture-linux.md).

On Windows the build copies FFmpeg's DLLs next to `camawesome.exe` and `camawesome-cli.exe`. It also runs `windeployqt` after each app build, so Qt's DLLs, plugins and QML imports sit next to `camawesome.exe`. The app then starts from the build folder by double-click, without Qt on `PATH`. Turn that off with `-DCAMAWESOME_DEPLOY_QT_IN_BUILD=OFF`. Without FFmpeg, `camawesome-cli capture` still measures capture but cannot write a file. Capture pipeline and the bench: [capture.md](capture.md).

## Options

| Option | Default | Effect |
|---|---|---|
| `CAMAWESOME_CHANNEL` | `dev` | `github`, `winget`, `steam`, `msstore`, `epic`, `gog`, `itch`. Store channels compile the self-updater out |
| `CAMAWESOME_VERSION_SUFFIX` | empty | Pre-release suffix, e.g. `-beta.1` |
| `CAMAWESOME_BUILD_APP` | `ON` | Off builds without Qt |
| `CAMAWESOME_BUILD_TESTS` | `ON` | |
| `CAMAWESOME_WITH_FFMPEG` | `OFF` | Links FFmpeg (LGPL shared build) for hardware encoding. Windows: `third_party/ffmpeg` or `FFMPEG_ROOT` (below) |
| `CAMAWESOME_WITH_WHISPER` | `OFF` | Builds whisper.cpp v1.9.6 (MIT, fetched by CMake) for on-device speech to text: the Transcribe button and `captions.transcribe`. CPU only, AVX2. Needs a model at run time (below) |
| `CAMAWESOME_WARNINGS_AS_ERRORS` | `OFF` | On in CI and release builds |

## Speech models

Transcription (`CAMAWESOME_WITH_WHISPER=ON`) needs a whisper.cpp model file, which is not in the repository or the installer. In the app, selecting a clip with sound shows **Get speech model (142 MB)** until one is installed: it downloads `ggml-base.en.bin` into the user's models folder (`speech.download` for other models). Or download one yourself, such as `ggml-base.en.bin` (148 MB, English) or `ggml-base.bin` (multilingual), from huggingface.co/ggerganov/whisper.cpp, and put it in `models/` next to the executable or in the user's data folder (`%APPDATA%\CamAwesome\models` on Windows). `CAMAWESOME_WHISPER_MODEL` names a file anywhere. For development, `third_party/whisper-models/` is ignored by git.

## Packaging

```powershell
scripts\package-windows.ps1 -Channel github
```

Fetches FFmpeg if needed, builds with it, and produces the setup `.exe`, portable `.zip` and `SHA256SUMS-windows.txt` in `build/windows-msvc-release/dist/`. It also copies the ZIP to `build/portable-latest/` and leaves it unzipped in `build/portable-test-latest/` to try out; that folder's `data/` (portable settings) is kept across rebuilds, and `-NoTestCopy` skips both. The ZIP needs no install: [packaging/README.md § Portable ZIP](../../packaging/README.md#portable-zip). Linux: `cpack -B dist` in the Linux build directory gives `.tar.gz` and `.deb`. Release process: [standards.md § Releases](standards.md#releases).

## Crash reports

On Windows the app installs a crash handler at start-up (`src/app/CrashReports.cpp`). An unhandled exception, an uncaught C++ exception or `abort()` writes a minidump (threads, stacks and the memory they point at, not the whole heap) to `%APPDATA%\Entergalactic LC\CamAwesome\crashes`, or `data\crashes` in a portable copy. The newest 10 are kept. Nothing is uploaded: the next start shows a banner with **Show report** and **Dismiss**, and the user decides whether to attach the file to a bug report.

To try it: `camawesome.exe --crash-test` crashes at once; the next start shows the banner. Open a `.dmp` in Visual Studio or WinDbg with the matching build's PDBs.

Why not Crashpad: it needs a server to send reports to and a separate handler process, and Release 1 has neither. The minidumps are the same format Crashpad sends, so moving to it later changes where reports go, not what they hold.
