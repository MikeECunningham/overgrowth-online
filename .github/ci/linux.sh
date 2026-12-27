#!/usr/bin/env bash
# Run as root inside a disposable SDK container, with the checkout at /og.
set -euo pipefail
if command -v dnf >/dev/null; then
    dnf --assumeyes --setopt=install_weak_deps=False install \
        gcc-c++ cmake git make python3 openssl-devel protobuf-devel protobuf-compiler \
        'pkgconfig(gl)' 'pkgconfig(glu)' 'pkgconfig(sdl2)' 'pkgconfig(SDL2_net)' \
        'pkgconfig(gtk+-2.0)' 'pkgconfig(ogg)' 'pkgconfig(vorbis)' 'pkgconfig(openal)' \
        'pkgconfig(libjpeg)' 'pkgconfig(libpng)' 'pkgconfig(zlib)' 'pkgconfig(bzip2)' \
        'pkgconfig(freetype2)'
else
    export DEBIAN_FRONTEND=noninteractive
    apt-get update
    apt-get install --yes --no-install-recommends build-essential ca-certificates \
        cmake git pkg-config python3 libgl-dev libglu1-mesa-dev libsdl2-dev libsdl2-net-dev \
        libgtk2.0-dev libogg-dev libvorbis-dev libopenal-dev libjpeg-dev libpng-dev \
        zlib1g-dev libbz2-dev libfreetype-dev libssl-dev libprotobuf-dev protobuf-compiler
fi

git config --global --add safe.directory "$PWD"
cmake -S Projects -B Build -DCMAKE_BUILD_TYPE=Release -DBUILD_OGDA=OFF \
    -DENABLE_STEAMWORKS=OFF -DENABLE_GAMENETWORKINGSOCKETS=ON -DAUX_DATA:PATH= -DDLSS_SDK:PATH=
cmake --build Build --target Overgrowth --parallel 4
./Build/OvergrowthOnline.bin.x86_64 --run-unit-tests --no-dialogues
