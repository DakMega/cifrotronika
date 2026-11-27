#!/usr/bin/env bash
set -e

echo "==> [1/3] Packaging Windows payload on Mac..."
python3 /Users/user/tapedb-vst/tools/package_windows_dist.py
cd /Users/user/tapedb-vst/dist/TapeDbVst-Windows-x64
COPYFILE_DISABLE=1 tar --exclude="._*" -czvf /tmp/TapeDb-dist.tar.gz .

echo "==> [2/3] Uploading payload to ASUS and compiling Inno Setup (.exe installer)..."
scp /tmp/TapeDb-dist.tar.gz winpc:"C:/Users/anastasia/TapeDb-dist.tar.gz"
ssh winpc "powershell -Command \"if (Test-Path 'C:\TapeDb_Dist') { Remove-Item 'C:\TapeDb_Dist' -Recurse -Force }; New-Item -ItemType Directory -Path 'C:\TapeDb_Dist' | Out-Null; cd C:\TapeDb_Dist; tar.exe -xzvf C:\Users\anastasia\TapeDb-dist.tar.gz; ISCC.exe TapeDbVst_Installer.iss\""

echo "==> [3/3] Fetching TapeDbVst_Setup_x64.exe back to Mac Documents..."
scp winpc:"C:/TapeDb_Dist/Output/TapeDbVst_Setup_x64.exe" /Users/user/Documents/TapeDbVst_Setup_x64.exe
scp /Users/user/Documents/TapeDbVst_Setup_x64.exe winpc:"C:/Users/Anastasia/Documents/TapeDbVst_Setup_x64.exe"

echo "=========================================================="
echo " Windows Installer successfully compiled & deployed!"
echo " Location (Mac):     /Users/user/Documents/TapeDbVst_Setup_x64.exe"
echo " Location (Windows): C:\Users\Anastasia\Documents\TapeDbVst_Setup_x64.exe"
echo "=========================================================="
