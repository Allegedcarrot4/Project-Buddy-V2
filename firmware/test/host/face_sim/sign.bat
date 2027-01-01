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
rem   3. Note the thumbprint from the output
rem
rem Steps to sign (run after every rebuild):
rem   3. Run this script: sign.bat
rem
rem =========================================================================

setlocal enabledelayedexpansion

set EXE=face_sim.exe
set CERT_SHA1=0F9E4AF1434BFFA51FCE61C55F5ABE3EE6624470

if not exist "%EXE%" (
    echo ERROR: %EXE% not found. Run build.bat first.
    exit /b 1
)

echo Signing %EXE% with certificate %CERT_SHA1%...
"C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe" sign /fd SHA256 /sha1 %CERT_SHA1% /t http://timestamp.digicert.com "%EXE%"

if errorlevel 1 (
    echo ERROR: Code signing failed.
    echo Make sure the certificate "%CERT_SHA1%" exists in your CurrentUser certificate store.
    echo Run the New-SelfSignedCertificate command at the top of this file to create it.
    exit /b 1
)

echo.
echo Successfully signed %EXE%

endlocal
