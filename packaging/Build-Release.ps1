[CmdletBinding()]
param(
    [string]$Build = 'out/ui-u7-gcc-release',
    [string]$Output = 'out/0.9.0-beta.1-x64',
    [string]$CMake = 'out/DevTools/cmake-4.4.4-windows-x86_64/bin/cmake.exe',
    [string]$Compiler = 'out/DevTools/Inno/ISCC.exe',
    [string]$SignCommand
)
$ErrorActionPreference = 'Stop'
$root = (New-Item -ItemType Directory -Path $Output).FullName
$stage = Join-Path $root 'stage'
& $CMake --install $Build --prefix $stage
if ($LASTEXITCODE) { throw 'Staging failed' }
foreach ($name in 'Paperly.exe','LICENSE','Install-Paperly.ps1','README.md','DEPENDENCIES.md','RELEASE-NOTES.md','export/pdfium.dll','export/pdf.exe','export/epub.exe','export/txt.exe','export/licenses/sources.txt','export/fonts.sha256') {
    if (!(Test-Path -LiteralPath (Join-Path $stage $name) -PathType Leaf)) { throw "Missing $name" }
}
$editor = Get-Item -LiteralPath (Join-Path $stage 'Paperly.exe')
if ($editor.VersionInfo.ProductVersion -ne '0.9.0-beta.1') { throw 'Wrong editor version' }
$flags = @('/Qp',"/DStage=$stage","/O$root")
if ($SignCommand) {
    $flags += '/DPublisherSigning',"/Spublisher=$SignCommand"
}
& $Compiler @flags "$PSScriptRoot/Paperly.iss"
if ($LASTEXITCODE) { throw 'Setup compiler failed' }
$setup = Get-ChildItem -LiteralPath $root -Filter '*-Setup.exe'
if (!$setup -or ($SignCommand -and (Get-AuthenticodeSignature $setup.FullName).Status -ne 'Valid')) {
    throw 'Missing setup or invalid publisher signature'
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($stage,($setup.FullName.Replace('-Setup.exe','.zip')))
Get-ChildItem -LiteralPath $root -File -Recurse | ForEach-Object {
    '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName).Hash,$_.FullName.Substring($root.Length+1)
} | Set-Content -LiteralPath (Join-Path $root 'SHA256SUMS.txt') -Encoding ascii
