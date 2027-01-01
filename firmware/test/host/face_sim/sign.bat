@echo off
rem =========================================================================
rem sign.bat - Code sign face_sim.exe with a self-signed code signing cert
rem =========================================================================
rem
rem Prerequisites:
rem   - Windows SDK must be installed (provides SignTool.exe)
rem   - A code signing certificate must exist in the CurrentUser MY store
rem     named "Project Buddy Code Signing"
rem
rem Steps to create the certificate (run once):
rem   1. Open PowerShell as Administrator
rem   2. Run:
rem      New-SelfSignedCertificate -Type CodeSigningCert `
rem         -Subject "CN=Project Buddy Code Signing" `
rem         -KeyUsage DigitalSignature `
rem         -KeyExportPolicy Exportable `
rem         -CertStoreLocation "Cert:\CurrentUser\My" `
rem         -NotAfter (Get-Date).AddYears(5)
rem
rem Steps to sign (run after every rebuild):
rem   3. Run this script: sign.bat
rem
rem =========================================================================

setlocal enabledelayedexpansion

set SIGNTOOL="C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe"
set EXE=face_sim.exe
set CERT_NAME="CN=Project Buddy Code Signing"

if not exist "%EXE%" (
    echo ERROR: %EXE% not found. Run build.bat first.
    exit /b 1
)

if not exist "%SIGNTOOL%" (
    echo ERROR: SignTool not found at %SIGNTOOL%
    echo Install the Windows SDK from https://developer.microsoft.com/windows/downloads/windows-sdk/
    exit /b 1
)

echo Signing %EXE% with certificate %CERT_NAME%...
"%SIGNTOOL%" sign /f "%CERT_NAME%" /t http://timestamp.digicert.com /td SHA256 /fd SHA256 "%EXE%"

if errorlevel 1 (
    echo ERROR: Code signing failed.
    echo Make sure the certificate "%CERT_NAME%" exists in your CurrentUser certificate store.
    echo Run the New-SelfSignedCertificate command at the top of this file to create it.
    exit /b 1
)

echo.
echo Successfully signed %EXE%

endlocal
