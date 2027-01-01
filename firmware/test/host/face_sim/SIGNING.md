# Code Signing for face_sim.exe

Windows Device Guard / Application Control blocks unsigned executables.
To run `face_sim.exe` on your machine, you need to sign it with a code
signing certificate that Windows trusts.

## One-Time Setup: Create the Certificate

Open PowerShell as **Administrator** and run:

```powershell
New-SelfSignedCertificate -Type CodeSigningCert `
  -Subject "CN=Project Buddy Code Signing" `
  -KeyUsage DigitalSignature `
  -KeyExportPolicy Exportable `
  -CertStoreLocation "Cert:\CurrentUser\My" `
  -NotAfter (Get-Date).AddYears(5)
```

This creates a self-signed code signing certificate in your personal
certificate store. It is valid for 5 years.

## Every Time You Rebuild: Sign the EXE

After rebuilding `face_sim.exe` with `build.bat`, run:

```powershell
.\sign.bat
```

This uses Windows SDK's `SignTool.exe` to sign the executable with your
certificate. After signing, Windows Device Guard will recognize the
certificate as trusted and allow the program to run.

## Sharing with Other Machines

If you want to run `face_sim.exe` on other Windows machines:

1. Export the certificate from your machine:
   ```powershell
   Export-Certificate -Cert "Cert:\CurrentUser\My\Project Buddy Code Signing" `
     -FilePath "ProjectBuddyCodeSigning.cer"
   ```

2. Copy `ProjectBuddyCodeSigning.cer` to the other machine.

3. On the other machine, import the certificate into **Trusted Publishers**:
   - Open `certlm.msc` (Local Computer certificate store)
   - Navigate to **Trusted Publishers > Certificates**
   - Right-click → **All Tasks → Import**
   - Select `ProjectBuddyCodeSigning.cer`
   - Place it in the **Trusted Publishers** store

4. Copy `face_sim.exe` and `raylib.dll` to the other machine and run it.

## Troubleshooting

| Problem | Solution |
|---------|----------|
| `SignTool not found` | Install the Windows SDK: https://developer.microsoft.com/windows/downloads/windows-sdk/ |
| `Certificate not found` | Run the `New-SelfSignedCertificate` command above first |
| `Access denied` | Run PowerShell as Administrator |
| `sign.bat` still blocked | Make sure the certificate is in **Trusted Publishers**, not just **Personal** |

## Notes

- The certificate is stored in your **CurrentUser** certificate store, not the machine store. If you sign in as a different Windows user, you'll need to create the cert again under that user.
- The self-signed certificate is only trusted on machines where you've imported the `.cer` file into Trusted Publishers. It is not trusted by default on other machines or by Windows SmartScreen.
- For public distribution, consider purchasing an EV Code Signing Certificate from a Certificate Authority instead.
