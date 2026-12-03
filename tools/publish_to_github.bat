@echo off
rem SpotiPilot - wysyla projekt z tego folderu na https://github.com/maciej-ro/SpotiPilot
rem  - przy pierwszym uruchomieniu laczy folder z repozytorium na GitHubie,
rem  - wczytuje update.bundle (paczke zmian od Claude), jesli lezy w glownym folderze,
rem  - zapisuje i wysyla Twoje wlasne zmiany w plikach.
setlocal
cd /d "%~dp0.."
set "URL=https://github.com/maciej-ro/SpotiPilot.git"
where git >nul 2>nul || if exist "C:\Program Files\Git\cmd\git.exe" set "PATH=C:\Program Files\Git\cmd;%PATH%"
where git >nul 2>nul || (echo [!] Nie znaleziono Gita. & pause & exit /b 1)

if not exist ".git" (
  echo Lacze folder z GitHubem...
  git init -q -b main || goto :fail
  git remote add origin %URL% || goto :fail
)
git remote set-url origin %URL%
git config user.name "Maciej Rogacki"
git config user.email "maciej-ro@users.noreply.github.com"
git config core.autocrlf true
echo Pobieram stan z GitHuba...
git fetch -q origin main || goto :fail
git rev-parse -q --verify HEAD >nul 2>nul || git reset -q origin/main || goto :fail

if exist "update.bundle" (
  echo Wczytuje update.bundle...
  git fetch -q update.bundle main || goto :fail
  git merge-base --is-ancestor origin/main FETCH_HEAD || (echo [!] update.bundle jest nieaktualny - popros Claude o nowy. & goto :fail)
  git reset -q FETCH_HEAD || goto :fail
  rem pliki z paczki, ktorych nie ma w folderze (np. .github), odtworz zamiast je usuwac
  for /f "delims=" %%f in ('git ls-files -d') do git checkout -q -- "%%f"
  del update.bundle
) else (
  git merge -q --ff-only origin/main 2>nul
)

git add -A
echo Zmienione pliki:
git status --short
git diff --cached --quiet || git commit -q -m "Update from desktop" || goto :fail
echo Wysylam na GitHuba...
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
