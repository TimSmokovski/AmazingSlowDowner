@echo off
rem Build AmazingSlowDowner.exe: a single program without dependencies (MSVC, static CRT).
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build mkdir build

set INC=/I third_party /I third_party\signalsmith-stretch /I third_party\signalsmith-linear\include /I third_party\rubberband
set CXXFLAGS=/nologo /c /O2 /Oi /GL /MT /DNDEBUG /DUNICODE /D_UNICODE /utf-8 /EHsc /std:c++17 /W3 /fp:fast /Fobuild\ %INC%

rem Rubber Band takes long to compile and never changes: build it once
if not exist build\rubberband.obj (
  cl /nologo /c /O2 /Oi /GL /MT /DNDEBUG /utf-8 /EHsc /std:c++17 /W0 /D_USE_MATH_DEFINES /DNOMINMAX ^
    /I third_party\rubberband /Fobuild\rubberband.obj third_party\rubberband\single\RubberBandSingle.cpp || exit /b 1
)
cl %CXXFLAGS% src\main.cpp src\ui.cpp src\engine.cpp src\metronome.cpp src\decode.cpp src\update.cpp || exit /b 1
cl /nologo /c /O2 /GL /MT /DNDEBUG /w /Fobuild\ third_party\stb_vorbis.c || exit /b 1
rc /nologo /fo build\app.res res\app.rc || exit /b 1

link /nologo /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /OUT:build\AmazingSlowDowner.exe ^
  build\main.obj build\ui.obj build\engine.obj build\metronome.obj build\decode.obj build\update.obj build\stb_vorbis.obj build\rubberband.obj build\app.res ^
  user32.lib gdi32.lib comctl32.lib comdlg32.lib shell32.lib ole32.lib gdiplus.lib advapi32.lib ^
  dwmapi.lib uxtheme.lib mfplat.lib mfreadwrite.lib mfuuid.lib winhttp.lib bcrypt.lib ^
  "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'" || exit /b 1

rem A running exe cannot be overwritten but can be renamed: swap files, open windows keep playing
rem Old copies go to build\old under a unique name; the ones no longer running are deleted
if not exist build\old mkdir build\old
del /q build\old\*.exe >nul 2>nul
if exist AmazingSlowDowner.old.exe move /y AmazingSlowDowner.old.exe build\old\AmazingSlowDowner_%RANDOM%%RANDOM%.exe >nul 2>nul
if exist AmazingSlowDowner.exe move /y AmazingSlowDowner.exe build\old\AmazingSlowDowner_%RANDOM%%RANDOM%.exe >nul || exit /b 1
move /y build\AmazingSlowDowner.exe AmazingSlowDowner.exe >nul || exit /b 1

echo OK
