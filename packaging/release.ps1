#requires -Version 7.2
# Run from any directory in a clean checkout. Never harvest a user's live app folder.
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    foreach ($tool in 'blood','clang','wix') { Get-Command $tool | Out-Null }
    if ((wix --version) -notlike '5.*') { throw 'Install WiX 5 to build the MSI.' }
    $manifest = Get-Content package.blood -Raw
    if ($manifest -notmatch 'version:\s*"(\d+\.\d+\.\d+)"') { throw 'Expected a semantic version' }
    $version = $Matches[1]
    $name = "BloodDrop-$version-windows-x64"
    $dist = (New-Item -ItemType Directory -Force dist).FullName
    $work = (New-Item -ItemType Directory -Path "$dist/build-$([guid]::NewGuid())").FullName
    $payload = New-Item -ItemType Directory "$work/BloodDrop"

    # Pin the official UI extension separately from the WiX CLI.
    $archive = "$dist/wixtoolset.ui.wixext.5.0.0.zip"
    if (!(Test-Path -LiteralPath $archive)) {
        Invoke-WebRequest 'https://api.nuget.org/v3-flatcontainer/wixtoolset.ui.wixext/5.0.0/wixtoolset.ui.wixext.5.0.0.nupkg' -OutFile $archive
    }
    if ((Get-FileHash -LiteralPath $archive).Hash -ne 'FD0CCFF8BF56EEB5FE306F3AD09EB74BA9546186F51D9D065F75DFC28310AA9D') {
        throw 'Unexpected WiX UI package hash'
    }
    Expand-Archive -LiteralPath $archive -DestinationPath "$work/ui"
    $extension = "$work/ui/wixext5/WixToolset.UI.wixext.dll"
    $exe = "$payload/BloodDrop.exe"
    blood build blooddrop.main --release -o $exe
    if ($LASTEXITCODE -or (Get-Item $exe).VersionInfo.ProductVersion -ne $version) {
        throw 'BloodDrop build or version check failed'
    }

    $dirs = [ordered]@{
        INSTALLFOLDER = ''
        Assets = 'assets'
        Native = 'native'
        WebView = 'native/webview2'
        Notices = 'notices'
    }
    # Stable Windows Installer identities across upgrades, one per directory.
    $component = @{
        INSTALLFOLDER = 'BE69BB24-1435-4932-AC00-BA7F5B04309D'
        Assets = 'BC67F6C7-42BA-4DD4-B075-74C1A6ACCA99'
        Native = '6996709E-3291-4DD2-96CD-029539057384'
        WebView = '73F08921-D3AE-45A0-8772-A5A567096E5B'
        Notices = 'EC646C25-39AC-445B-9B3B-75866E53C4C9'
    }
    $files = @{
        INSTALLFOLDER = @('LICENSE')
        Assets = @('lucide.ttf','lucide-LICENSE')
        WebView = @('WebView2Loader.dll','LICENSE.txt')
        Notices = @('Blood-LICENSE','Blood-NOTICES.md','UNICODE-LICENSE.txt')
    }
    $include = @('<Include xmlns="http://wixtoolset.org/schemas/v4/wxs">')
    foreach ($id in $dirs.Keys) {
        $dir = $dirs[$id]
        $target = Join-Path $payload $dir
        if ($dir) { New-Item -ItemType Directory $target | Out-Null }
        foreach ($file in $files[$id]) {
            Copy-Item -LiteralPath (Join-Path $PWD $dir $file) -Destination $target
        }
        $include += '<Component Id="Files_{0}" Directory="{0}" Guid="{1}">' -f $id,$component[$id]
        $include += '<RegistryValue Root="HKCU" Key="Software\BloodDrop\Installer" Name="{0}" Type="string" Value="{1}" KeyPath="yes" />' -f $id,$version
        $include += '<RemoveFolder Id="Clean_{0}" On="uninstall" />' -f $id
        if ($id -eq 'INSTALLFOLDER') {
            $include += '<RemoveFolder Id="Clean_Programs" Directory="Programs" On="uninstall" />'
        }
        foreach ($file in Get-ChildItem -LiteralPath $target -File) {
            $relative = [IO.Path]::GetRelativePath($payload.FullName,$file.FullName)
            $include += '<File Source="$(var.Work)\BloodDrop\{0}" />' -f $relative
        }
        $include += '</Component>'
    }
    $include + '</Include>' | Set-Content "$work/payload.wxi" -Encoding utf8
    $license = (Get-Content LICENSE -Raw).Trim() -replace '\r?\n\r?\n','\par\par ' -replace '\r?\n',' '
    ('{\rtf1\ansi\deff0{\fonttbl{\f0 Segoe UI;}}\fs18 ' + $license + '}') | Set-Content "$work/license.rtf" -Encoding ascii
    $msi = "$name.msi"
    $zip = "$name-portable.zip"
    wix build packaging/BloodDrop.wxs -arch x64 -ext $extension -i $work -d "Work=$work" -d "Version=$version" -intermediateFolder "$work/obj" -pdbtype none -out "$work/$msi"
    if ($LASTEXITCODE) { throw 'MSI build failed' }
    [IO.Compression.ZipFile]::CreateFromDirectory($payload.FullName,"$work/$zip",[IO.Compression.CompressionLevel]::Optimal,$true)
    $sums = foreach ($file in $msi,$zip) {
        Copy-Item -LiteralPath "$work/$file" -Destination $dist -Force
        '{0}  {1}' -f (Get-FileHash "$dist/$file").Hash.ToLowerInvariant(),$file
    }
    $sums | Set-Content "$dist/SHA256SUMS.txt" -Encoding ascii
    $sums
} finally {
    Pop-Location
}
