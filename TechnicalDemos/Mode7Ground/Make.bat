@echo off
REM create obj and bin folders if non exiting, since
REM the development tools will not create them themselves
if not exist obj mkdir obj
if not exist bin mkdir bin

echo.
echo Import embedded data files
echo --------------------------
tiled2vircon Maps\IslandMap.tmx -o obj\ || goto :failed

echo.
echo Compile the C code
echo --------------------------
compile Mode7Ground.c -o obj\Mode7Ground.asm || goto :failed

echo.
echo Assemble the ASM code
echo --------------------------
assemble obj\Mode7Ground.asm -o obj\Mode7Ground.vbin || goto :failed

echo.
echo Convert the PNG textures
echo --------------------------
png2vircon Textures\TerrainPatches.png -o obj\TerrainPatches.vtex || goto :failed
png2vircon Textures\Background.png     -o obj\Background.vtex     || goto :failed

echo.
echo Pack the ROM
echo --------------------------
packrom Mode7Ground.xml -o bin\Mode7Ground.v32 || goto :failed
goto :succeeded

:failed
echo.
echo BUILD FAILED
exit /b %errorlevel%

:succeeded
echo.
echo BUILD SUCCESSFUL
exit /b

@echo on