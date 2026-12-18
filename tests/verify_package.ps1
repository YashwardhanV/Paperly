[CmdletBinding()]
param(
    [string] $Stage = 'out/phase-seven-x64',
    [string] $Destination = 'out/phase-seven-install-check',
    [string] $Archive = 'out/Paperly-Phase-7-x64.zip'
)
$ErrorActionPreference = 'Stop'
$source = (Resolve-Path -LiteralPath $Stage).Path
$folder = [IO.Path]::GetFullPath((Join-Path (Get-Location).Path $Destination))
$extracted = Join-Path $folder 'extracted'
$app = Join-Path $folder 'app'
$menu = Join-Path $folder 'menu'
$report = Join-Path $folder 'verification.txt'
New-Item -ItemType Directory -Force -Path $folder | Out-Null
if (Test-Path -LiteralPath $Archive) { throw "Choose a fresh output ZIP" }
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($source,[IO.Path]::GetFullPath((Join-Path (Get-Location).Path $Archive)))
[IO.Compression.ZipFile]::ExtractToDirectory((Resolve-Path -LiteralPath $Archive).Path,$extracted)
$installer = Join-Path $extracted 'Install-Paperly.ps1'
& $installer -InstallDirectory $app -StartMenuDirectory $menu
& $installer -InstallDirectory $app -StartMenuDirectory $menu
$shell = New-Object -ComObject WScript.Shell
foreach ($name in @('Paperly','Paperly Quick Note')) {
    $shortcut = $shell.CreateShortcut((Join-Path $menu ($name + '.lnk')))
    $arguments = if ($name -eq 'Paperly') { '' } else { '--quick' }
    if ($shortcut.TargetPath -ne (Join-Path $app 'Paperly.exe') -or $shortcut.Arguments -ne $arguments) {
        throw "Wrong shortcut for $name"
    }
}
$files = Get-ChildItem -LiteralPath $source -File -Recurse
foreach ($file in $files) {
    $relative = $file.FullName.Substring($source.Length + 1)
    $hash = (Get-FileHash -LiteralPath $file.FullName).Hash
    foreach ($target in @($app,$extracted)) {
        if ($target -eq $app -and $relative -eq 'Install-Paperly.ps1') { continue }
        if ($hash -ne (Get-FileHash -LiteralPath (Join-Path $target $relative)).Hash) { throw "Mismatch $relative" }
    }
}
@(
    "Verified $($files.Count) staged and extracted files, installed runtime and both shortcut targets after two installations."
    "ZIP SHA256 $((Get-FileHash -LiteralPath $Archive).Hash)"
    "EXE SHA256 $((Get-FileHash -LiteralPath (Join-Path $app 'Paperly.exe')).Hash)"
) | Set-Content -LiteralPath $report -Encoding UTF8
Get-Content -LiteralPath $report
