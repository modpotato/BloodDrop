# Windows release build

Use PowerShell 7.2 or newer on Windows x64. Install Blood 0.0.26, Clang, the Windows SDK, the .NET SDK and WiX 5. The package manifest supplies the app version and Explorer icon. From the repository root, run

```powershell
# Once, if WiX isn't installed
dotnet tool install --global wix --version 5.0.0

blood check
blood lint
blood test
pwsh -NoProfile -File packaging/release.ps1
```

The script downloads the WiX 5.0.0 UI extension from NuGet into `dist` and checks its SHA-256 before use. It builds a fresh release executable, copies only the listed runtime files into a new staging folder, then writes an x64 MSI, a portable ZIP and `SHA256SUMS.txt` into `dist`. Both builds are unsigned. The checksum file covers the two archives.

The installer creates a Start menu shortcut and registers BloodDrop in Installed apps for the current user. It remembers the installation path for upgrades and removal. Keep the upgrade and component GUIDs stable between releases. Uninstall preserves the `.local` profile folder and WebView2 data. The ZIP has the same runtime files and needs a writable directory.

Before publishing, test installation, startup and removal on a clean Windows profile. Check that the shortcut points at the installed executable, compare the installed files to the extracted ZIP, and confirm that removing the app preserves user-created files. Attach only the three release outputs listed above.
