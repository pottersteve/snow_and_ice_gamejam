# Snow and Ice Game Jam

GitHub Actions builds the game for Linux x64, macOS (Apple Silicon and Intel), and Windows x64. Open a successful run under **Actions → Build**, download your platform’s artifact, and extract the archive. Run `./snow_and_ice` on Linux, open `snow_and_ice.app` on macOS, or run `snow_and_ice.exe` on Windows. The Linux build targets Ubuntu 24.04 and uses the system’s X11 and OpenGL libraries.

## Build locally

Use CMake 3.28 or newer, a C++17 compiler, and Git or a downloaded copy of the source. CMake downloads and builds SFML 3.0.2 automatically. On macOS, install the Xcode command line tools. On Windows, install Visual Studio 2022 with the Desktop development with C++ workload. On Ubuntu, install the development dependencies with:

```sh
sudo apt-get install build-essential libgl1-mesa-dev libudev-dev libxcursor-dev libxi-dev libxrandr-dev
```

Run these commands from the repository root:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
cmake --install build --config Release --prefix build/package
```

The runnable game is in `build/package`.
