#!/bin/bash

# define an abort function to call on error
abort_build()
{
    echo
    echo BUILD FAILED
    exit 1
}

# create obj and bin folders if non exiting, since
# the development tools will not create them themselves
mkdir -p obj
mkdir -p bin

echo
echo Import embedded data files
echo --------------------------
tiled2vircon Maps/IslandMap.tmx -o obj/ || abort_build

echo
echo Compile the C code
echo --------------------------
compile Mode7Ground.c -o obj/Mode7Ground.asm || abort_build

echo
echo Assemble the ASM code
echo --------------------------
assemble obj/Mode7Ground.asm -o obj/Mode7Ground.vbin  || abort_build

echo
echo Convert the PNG textures
echo --------------------------
png2vircon Textures/TerrainPatches.png -o obj/TerrainPatches.vtex || abort_build
png2vircon Textures/Background.png     -o obj/Background.vtex     || abort_build

echo
echo Pack the ROM
echo --------------------------
packrom Mode7Ground.xml -o bin/Mode7Ground.v32 || abort_build

echo
echo BUILD SUCCESSFUL
