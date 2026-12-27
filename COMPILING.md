# How To Compile Overgrowth

To compile and run Overgrowth, you first need to have installed a commercial version of the game. 
If you're on steam, you'll also want to make sure you're using the internal_testing branch to have the latest set of data-files for the game.
The reason for this is that you want the Data/ folder from the game.

These instructions assume you've already managed to download the project and have it in a local folder. There's no need to try and initialize the submodules unless you are an official developer of Wolfire, as those repos are private and primarily used by the build system for deployment. Make sure that the folder depth isn't too great, as this can cause some issues. From now we'll assume you've downloaded the repo into the following folder on windows ```C:\overgrowth``` and ```~/overgrowth``` on unix-like systems.

# Dependencies

## Windows

To compile Overgrowth on windows you'll need the following to be installed before you start:
* CMake https://github.com/Kitware/CMake/releases/download/v3.23.0/cmake-3.23.0-windows-x86_64.msi
* Visual Studio 2022 Community Edition https://visualstudio.microsoft.com/downloads/

## MacOSX

On MacOSX, you'll need to install XCode and CMake before you can compile the project.

After that you may need to start XCode once before building the project, to ensure that everything is configured. You may also have to install the command line XCode tools.

## Linux (x86-64)

Use a C++17 compiler, CMake 3.22.1 or newer, and a graphics driver with Vulkan or OpenGL support.
The standalone network build needs OpenSSL, the Protobuf headers and the matching `protoc` compiler.

On Fedora

```sh
sudo dnf install gcc-c++ cmake git make python3 'pkgconfig(gl)' 'pkgconfig(glu)' 'pkgconfig(sdl2)' 'pkgconfig(SDL2_net)' 'pkgconfig(gtk+-2.0)' 'pkgconfig(ogg)' 'pkgconfig(vorbis)' 'pkgconfig(openal)' 'pkgconfig(libjpeg)' 'pkgconfig(libpng)' 'pkgconfig(zlib)' 'pkgconfig(bzip2)' 'pkgconfig(freetype2)' openssl-devel protobuf-devel protobuf-compiler
```

On Debian or Ubuntu

```sh
sudo apt install build-essential cmake git pkg-config python3 mesa-common-dev libglu1-mesa-dev libsdl2-dev libsdl2-net-dev libgtk2.0-dev libogg-dev libvorbis-dev libopenal-dev libjpeg-dev libpng-dev zlib1g-dev libbz2-dev libfreetype-dev libssl-dev libprotobuf-dev protobuf-compiler
```

# How To Compile

## Windows

1. Make sure you have an installed copy of Overgrowth and find the path to the install. If you've installed the game via Steam you can get the path by right clicking the game in the Steam games list, press Properties, go to Local Files and press Browse. This will open explorer window with the game path, copy that path into your clipboard. example: ```E:\SteamLibrary\steamapps\common\Overgrowth```

2. Go to the Overgrowth git repo folder and create a new subfolder named "Build" example ```C:\overgrowth\Build```

3. Open a windows cmd (alternatively a git bash console) in the build folder you just created.

4. Run the following command ```cmake ../Projects -DAUX_DATA="E:/SteamLibrary/steamapps/common/Overgrowth"```. Replace the path with your own Overgrowth install, and switch the path separators from ```\``` to ```/```

5. Open the generated ```Overgrowth.sln``` file using Visual Studio 2022

6. Press the "Local Windows Debugger" button to compile and start the game.

## MacOSX

1. Go to the folder of the project
2. Create a build directory ```% mkdir Build```
3. Switch the terminal to the directory you just created. ```% cd Build```
4. Run cmake to generate Makefiles, include the path to an already installed instance of Overgrowth ```% cmake ../Projects -DAUX_DATA="/path/to/installed/Overgrowth.app/Contents/MacOS"```
5. Run make to build the game ```% make```
6. Run the game by first moving to the project directory ```% cd ..```
7. Then start the game ```% ./Build/Overgrowth.app/Contents/MacOS/Overgrowth```

## Linux

From the repository root, configure a standalone network client and start it with the installed game data.

```sh
cmake -S Projects -B Build -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_OGDA=OFF -DENABLE_STEAMWORKS=OFF -DENABLE_GAMENETWORKINGSOCKETS=ON
cmake --build Build --target Overgrowth --parallel 6
./play-linux.sh
```

The launcher searches the default Steam libraries, including Flatpak. For a custom library use
`OVERGROWTH_DATA="/path/to/steamapps/common/Overgrowth" ./play-linux.sh`.
It leaves the installed game untouched. Use `OG_BUILD_DIR` to change the build folder.
Configuration and logs live under `~/.local/share/OvergrowthOnline` by default.

The first build fetches pinned sources for GameNetworkingSockets 1.4.0 and glslang 16.2.0.
For offline builds, pass `-DOVERGROWTH_GNS_SOURCE_DIR=/path/to/GameNetworkingSockets` and
`-DOVERGROWTH_GLSLANG_SOURCE_DIR=/path/to/glslang` to CMake.
The Vulkan compiler loads from `Build/lib64`. If you already provide matching
`libglslang.so` and `libglslang-default-resource-limits.so`, use `-DBUILD_LINUX_GLSLANG=OFF`.

To test a camp with a second client and a late joiner, close any running game, set
`OVERGROWTH_DATA` to your Steam installation folder and run
`python3 -I Tools/ogmp.py run lobby_flow` from the checkout with a graphics session.
The harness writes separate profiles under `test/run`. Screenshots and logs go to `test/results`.
The asset-free tests run with `./Build/OvergrowthOnline.bin.x86_64 --run-unit-tests --no-dialogues`.
