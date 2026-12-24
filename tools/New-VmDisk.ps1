[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
$build = Join-Path $project 'build'
New-Item -ItemType Directory -Force -Path $build | Out-Null
$vhd = Join-Path $build 'os.vhd'
$scriptPath = Join-Path $build 'diskpart-os.txt'
if (Test-Path -LiteralPath $vhd) {
    throw "Disk already exists at $vhd"
}
Set-Content -LiteralPath $scriptPath -Encoding ascii -Value ('create vdisk file="{0}" maximum=32 type=fixed' -f $vhd)
$diskpart = Start-Process -FilePath diskpart.exe -ArgumentList @('/s', ('"{0}"' -f $scriptPath)) -Wait -PassThru -WindowStyle Hidden
if ($diskpart.ExitCode -ne 0 -or -not (Test-Path -LiteralPath $vhd)) {
    throw 'DiskPart could not create the fixed VHD.'
}
