# Code Signing for face_sim.exe

Windows Device Guard / Application Control blocks unsigned executables.
To run `face_sim.exe` on your machine, you need to sign it with a code
signing certificate that Windows trusts.

## One-Time Setup: Create the Certificate

Open **PowerShell as Administrator** and run:

```powershell
New-SelfSignedCertificate -Type CodeSigningCert `
  -Subject "CN=Project Buddy Code Signing" `
  -KeyUsage DigitalSignature `
  -KeyExportPolicy Exportable `
  -CertStoreLocation "Cert:\CurrentUser\My" `
  -NotAfter (Get-Date).AddYears(5)
```

Note the **thumbprint** from the output (e.g. `0F9E4AF1434BFFA51FCE61C55F5ABE3EE6624470`).

## Every Time You Rebuild: Sign the EXE

After rebuilding `face_sim.exe` with `build.bat`, run:

```powershell
.\sign.bat
```

This uses Windows SDK's `SignTool.exe` to sign the executable with your
certificate.

## If Device Guard Still Blocks It

Device Guard may require the certificate to be in the **Local Machine**
Trusted Publishers store, not just your personal store. Run **PowerShell as
Administrator** and run:

```powershell
# Export the certificate
Get-ChildItem Cert:\CurrentUser\My | Where-Object { $_.Subject -eq "CN=Project Buddy Code Signing" } | Export-Certificate -FilePath "ProjectBuddyCodeSigning.cer"

# Import into Local Machine Trusted Publishers
Import-Certificate -FilePath "ProjectBuddyCodeSigning.cer" -CertStoreLocation "Cert:\LocalMachine\TrustedPublisher"
```

Or use the GUI:
1. Press `Win + R`, type `certlm.msc`, press Enter
2. Navigate to **Personal > Certificates**, find "Project Buddy Code Signing"
3. Right-click → **All Tasks → Export** → save as `.cer`
4. Navigate to **Trusted Publishers > Certificates**
5. Right-click → **All Tasks → Import** → select the `.cer` file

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
| `Device Guard still blocks` | Import the cert into **LocalMachine\TrustedPublisher** (requires admin) |

## Notes

- The certificate is stored in your **CurrentUser** certificate store. If you sign in as a different Windows user, you'll need to create the cert again under that user.
- The self-signed certificate is only trusted on machines where you've imported the `.cer` file into Trusted Publishers. It is not trusted by default on other machines or by Windows SmartScreen.
- For public distribution, consider purchasing an EV Code Signing Certificate from a Certificate Authority instead.
