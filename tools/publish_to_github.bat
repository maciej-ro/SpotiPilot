@echo off
rem SpotiPilot - wysyla zmiany z tego folderu na https://github.com/maciej-ro/SpotiPilot
rem Jesli w glownym folderze projektu lezy update.bundle (np. od Claude), najpierw go wczytuje.
setlocal
cd /d "%~dp0.."
where git >nul 2>nul || if exist "C:\Program Files\Git\cmd\git.exe" set "PATH=C:\Program Files\Git\cmd;%PATH%"
where git >nul 2>nul || (echo [!] Nie znaleziono Gita. & pause & exit /b 1)
git remote set-url origin https://github.com/maciej-ro/SpotiPilot.git 2>nul || git remote add origin https://github.com/maciej-ro/SpotiPilot.git
echo Pobieram zmiany z GitHuba...
git pull -q --ff-only origin main || goto :fail
if exist "update.bundle" (
  echo Wczytuje update.bundle...
  git fetch -q update.bundle main || goto :fail
  git merge -q --ff-only FETCH_HEAD || goto :fail
  del update.bundle
)
echo Wysylam na GitHuba (maciej-ro/SpotiPilot)...
git push -u origin main || goto :fail
echo.
echo Gotowe: https://github.com/maciej-ro/SpotiPilot
start "" https://github.com/maciej-ro/SpotiPilot
pause
exit /b 0
:fail
echo.
echo [!] Nie udalo sie - zrob zdjecie tego okna.
pause
exit /b 1
