@echo off
rem SpotiPilot - flash the firmware to a Waveshare ESP32-C6-Touch-AMOLED-2.16 over USB-C.
rem Wgrywa SpotiPilot na plytke przez USB-C. Ustawienia zapisane na plytce zostaja.
setlocal
cd /d "%~dp0"
set "REL=%~dp0..\release"
set "VENV=%~dp0.venv"

if exist "%VENV%\Scripts\python.exe" goto :have_venv
set "PY="
where py >nul 2>nul && set "PY=py -3"
if not defined PY where python >nul 2>nul && set "PY=python"
if not defined PY goto :nopy
echo Creating Python environment / Tworze srodowisko Pythona...
%PY% -m venv "%VENV%" || goto :fail
:have_venv
"%VENV%\Scripts\python.exe" -m esptool version >nul 2>nul || "%VENV%\Scripts\python.exe" -m pip install --quiet esptool || goto :fail

echo.
echo Flashing SpotiPilot / Wgrywam SpotiPilot...
echo If it fails: hold BOOT, press PWR, release BOOT and run this again.
echo Jesli sie nie uda: przytrzymaj BOOT, nacisnij PWR, pusc BOOT i uruchom ponownie.
"%VENV%\Scripts\python.exe" -m esptool --chip esp32c6 -b 921600 write-flash ^
  0x0 "%REL%\bootloader.bin" ^
  0x8000 "%REL%\partitions.bin" ^
  0xe000 "%REL%\boot_app0.bin" ^
  0x10000 "%REL%\SpotifyPilot.bin"
if errorlevel 1 goto :fail
echo.
echo Done - the board restarts now. / Gotowe - plytka uruchomi sie ponownie.
pause
exit /b 0
:nopy
echo [!] Python 3.10+ not found - install it from https://www.python.org
:fail
echo [!] Flashing failed / Wgrywanie nie powiodlo sie.
pause
exit /b 1
