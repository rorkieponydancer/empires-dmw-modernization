@echo off
setlocal
rem LLVM_MINGW is the bin directory that holds i686-w64-mingw32-clang.exe.
rem If it is unset, use C:\Tools\llvm-mingw\bin when that compiler is present,
rem otherwise the compilers named below must be on PATH.
if not defined LLVM_MINGW set "LLVM_MINGW=C:\Tools\llvm-mingw\bin"
if exist "%LLVM_MINGW%\i686-w64-mingw32-clang.exe" (
  set "CC=%LLVM_MINGW%\i686-w64-mingw32-clang.exe"
  set "CXX=%LLVM_MINGW%\i686-w64-mingw32-clang++.exe"
) else (
  set "CC=i686-w64-mingw32-clang.exe"
  set "CXX=i686-w64-mingw32-clang++.exe"
)
rem ORIG_DLL is optional. When that file exists, regenerate the export stubs.
rem When it does not, keep the checked-in exports.def, fwd.S, stubs.S, and names.inc.
if not defined ORIG_DLL set "ORIG_DLL=%~dp0DX8HRTnLDisplay.orig"
if exist "%ORIG_DLL%" (
  py -3 "%~dp0gen_stubs.py" "%ORIG_DLL%" "%~dp0."
  if errorlevel 1 exit /b 1
)
set "OBJ=%~dp0obj"
if not exist "%OBJ%" mkdir "%OBJ%"
set "CXXFLAGS=-c -O2 -std=c++17 -DD3D8TO9NOLOG -DNOMINMAX -fno-stack-protector -Wno-unknown-pragmas -Wno-delete-non-virtual-dtor"
"%CC%" -c -O2 -fno-stack-protector -o "%OBJ%\proxy.o" "%~dp0proxy.c"
if errorlevel 1 exit /b 1
for %%F in (d3d8to9.cpp d3d8to9_base.cpp d3d8to9_device.cpp d3d8to9_index_buffer.cpp d3d8to9_surface.cpp d3d8to9_swap_chain.cpp d3d8to9_texture.cpp d3d8to9_vertex_buffer.cpp d3d8to9_volume.cpp d3d8types.cpp interface_query.cpp edmw_log.cpp edmw_shader.cpp edmw_hd.cpp edmw_zoom.cpp) do (
  "%CXX%" %CXXFLAGS% -o "%OBJ%\%%~nF.o" "%~dp0d3d8to9\%%F"
  if errorlevel 1 exit /b 1
)
"%CXX%" -shared -O2 -static-libgcc -static-libstdc++ -fno-stack-protector -o "%~dp0DX8HRTnLDisplay.dll" "%OBJ%\proxy.o" "%~dp0fwd.S" "%~dp0stubs.S" "%~dp0hook.S" "%OBJ%\d3d8to9.o" "%OBJ%\d3d8to9_base.o" "%OBJ%\d3d8to9_device.o" "%OBJ%\d3d8to9_index_buffer.o" "%OBJ%\d3d8to9_surface.o" "%OBJ%\d3d8to9_swap_chain.o" "%OBJ%\d3d8to9_texture.o" "%OBJ%\d3d8to9_vertex_buffer.o" "%OBJ%\d3d8to9_volume.o" "%OBJ%\d3d8types.o" "%OBJ%\interface_query.o" "%OBJ%\edmw_log.o" "%OBJ%\edmw_shader.o" "%OBJ%\edmw_hd.o" "%OBJ%\edmw_zoom.o" "%~dp0exports.def" -ld3d9 -lgdi32 -luser32 -lkernel32 -lpsapi -ladvapi32 -Wl,--enable-stdcall-fixup
exit /b %errorlevel%
