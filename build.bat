@echo off
rem Build UnityTL (can MinGW: scoop install mingw, va cmake: scoop install cmake)
setlocal
set PATH=%USERPROFILE%\scoop\apps\mingw\current\bin;%PATH%
cmake -S "%~dp0." -B "%~dp0build\cm" -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release || goto :err
cmake --build "%~dp0build\cm" -j 8 || goto :err
if not exist "%~dp0dist" mkdir "%~dp0dist"
rem a running exe is locked by Windows: say so instead of silently keeping the old binary in dist
for %%f in (unitytl.exe unitytl-cli.exe unitytl-web.exe) do (
  copy /y "%~dp0build\cm\%%f" "%~dp0dist\" >nul || (
    echo KHONG CHEP DUOC dist\%%f - app dang mo? Tat app roi chay lai build.bat.
    goto :err
  )
)
echo.
echo Xong: %~dp0dist\unitytl.exe
exit /b 0
:err
echo BUILD LOI
exit /b 1
