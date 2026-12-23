[CmdletBinding()]
param(
    [string] $InstallDirectory = (Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Programs/Paperly'),
    [string] $StartMenuDirectory = [Environment]::GetFolderPath('Programs')
)

$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot 'Paperly.exe'
if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
    throw 'Run this script from the folder staged by cmake --install.'
}

$install = [IO.Path]::GetFullPath($InstallDirectory)
$startMenu = [IO.Path]::GetFullPath($StartMenuDirectory)
New-Item -ItemType Directory -Force -Path $install, $startMenu | Out-Null
$executable = Join-Path $install 'Paperly.exe'
$helpers = Join-Path $PSScriptRoot 'export'
foreach ($name in @('txt.exe','pdf.exe','epub.exe','pdfium.dll','fonts','licenses')) {
    if (-not (Test-Path -LiteralPath (Join-Path $helpers $name))) {
        throw 'Extract the complete Paperly package, including its export folder.'
    }
}
Copy-Item -LiteralPath $helpers -Destination $install -Recurse -Force
foreach ($name in @('LICENSE','README.md','DEPENDENCIES.md','RELEASE-NOTES.md')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $install -Force
}
Copy-Item -LiteralPath $source -Destination $executable

$shell = New-Object -ComObject WScript.Shell
foreach ($entry in @(
        @{ Name = 'Paperly'; Arguments = '' },
        @{ Name = 'Paperly Quick Note'; Arguments = '--quick' }
    )) {
    $shortcut = $shell.CreateShortcut((Join-Path $startMenu ($entry.Name + '.lnk')))
    $shortcut.TargetPath = $executable
    $shortcut.Arguments = $entry.Arguments
    $shortcut.WorkingDirectory = $install
    $shortcut.Description = $entry.Name
    $shortcut.Save()
}

Write-Output "Installed Paperly at $executable"
