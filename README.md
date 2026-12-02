# Snow and Ice Game Jam

GitHub Actions builds the game for Linux x64, macOS arm64 (Apple Silicon), and Windows x64. Open a successful run under **Actions → Build**, download the artifact for your platform, and extract the archive. The Linux build targets Ubuntu 24.04 and uses the system’s X11 and OpenGL libraries.

| Platform | CMake preset | CI artifact | Game |
| --- | --- | --- | --- |
| Linux x64 | `linux-x64` | `snow-and-ice-linux-x64` | `./snow_and_ice` |
| macOS arm64 | `macos-arm64` | `snow-and-ice-macos-arm64` | `snow_and_ice.app` |
| Windows x64 | `windows-x64` | `snow-and-ice-windows-x64` | `snow_and_ice.exe` |

## Build locally

Use CMake 3.28 or newer, a C++17 compiler, and a checkout or downloaded copy of the source. CMake downloads and builds SFML 3.1.0 automatically.

- **Linux:** Install Ninja and the development dependencies. The command below uses Ubuntu package names.
- **macOS:** Install Ninja and the Xcode command line tools (`xcode-select --install`).
- **Windows:** Install Visual Studio 2022 with the **Desktop development with C++** workload.

```sh
sudo apt-get install build-essential ninja-build libgl1-mesa-dev libudev-dev libxcursor-dev libxi-dev libxrandr-dev
```

Run the following commands from the repository root. On macOS or Windows, replace `linux-x64` in all three commands with the preset from the table.

```sh
cmake --preset linux-x64
cmake --build --preset linux-x64 --parallel
cmake --install build/linux-x64 --config Release --prefix build/package
```

The runnable game is in `build/package`.
