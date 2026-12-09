$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force -Path build | Out-Null
lib /nologo /def:third_party\vicehook\ViceHook.def /machine:x64 /out:build\ViceHook.lib
cl /nologo /std:c++17 /O2 /EHsc /MT /utf-8 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS `
   /I third_party\miniaudio /I third_party\vicehook\inc `
   /LD src\main.cpp /Fo:build\ /Fe:build\SelfRadio.asi `
   /link build\ViceHook.lib user32.lib ole32.lib gdiplus.lib
Copy-Item build\SelfRadio.asi dist\mods\SelfRadio.asi -Force
Write-Host 'Built build\SelfRadio.asi and copied it to dist\mods'
