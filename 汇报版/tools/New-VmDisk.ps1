[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
$build = Join-Path $project 'build'
New-Item -ItemType Directory -Force -Path $build | Out-Null
# 只创建固定大小的虚拟硬盘，MBR和文件系统由Install-Image.ps1写入
$vhd = Join-Path $build 'os.vhd'
$scriptPath = Join-Path $build 'diskpart-os.txt'
if (Test-Path -LiteralPath $vhd) {
    throw "Disk already exists at $vhd"
}
# 生成DiskPart命令，maximum以MB为单位，type=fixed表示固定大小
Set-Content -LiteralPath $scriptPath -Encoding ascii -Value ('create vdisk file="{0}" maximum=32 type=fixed' -f $vhd)
# 等待DiskPart执行完毕，检查退出码和虚拟盘文件
$diskpart = Start-Process -FilePath diskpart.exe -ArgumentList @('/s', ('"{0}"' -f $scriptPath)) -Wait -PassThru -WindowStyle Hidden
if ($diskpart.ExitCode -ne 0 -or -not (Test-Path -LiteralPath $vhd)) {
    throw 'DiskPart could not create the fixed VHD.'
}
