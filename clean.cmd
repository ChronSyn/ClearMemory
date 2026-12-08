@echo off
rem Removes build output (build\ and dist\).
cd /d "%~dp0"
if exist build rmdir /s /q build
if exist dist rmdir /s /q dist
echo Cleaned.
