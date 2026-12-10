@echo off
rem Build render_test.exe (engine check without a sound card).
setlocal
cd /d "%~dp0.."
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build\test mkdir build\test
set INC=/I third_party /I third_party\signalsmith-stretch /I third_party\signalsmith-linear\include /I third_party\rubberband
if not exist build\test\rubberband.obj (
  cl /nologo /c /O2 /MT /DNDEBUG /utf-8 /EHsc /std:c++17 /W0 /D_USE_MATH_DEFINES /DNOMINMAX ^
    /I third_party\rubberband /Fobuild\test\rubberband.obj third_party\rubberband\single\RubberBandSingle.cpp || exit /b 1
)
cl /nologo /O2 /MT /DNDEBUG /DUNICODE /D_UNICODE /utf-8 /EHsc /std:c++17 /W3 /fp:fast /D_CRT_SECURE_NO_WARNINGS %INC% ^
  /Fobuild\test\ /Fe:build\test\render_test.exe ^
  tests\render_test.cpp src\engine.cpp src\decode.cpp third_party\stb_vorbis.c build\test\rubberband.obj ^
  ole32.lib mfplat.lib mfreadwrite.lib mfuuid.lib || exit /b 1
echo OK
