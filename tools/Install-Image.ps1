[CmdletBinding()]
param([switch]$Replace)

$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
$build = Join-Path $project 'build'
$vhd = Join-Path $build 'os.vhd'
$flat = Join-Path $build 'os-flat.vmdk'
$descriptor = Join-Path $build 'os.vmdk'
$diskSize = 32MB
$sector = 512
$fsLba = 2048
$dataStart = 17
$fileSectors = 32
$inodeCount = 128
$swapLba = 10240
$swapSlots = 4096

function Write-At([IO.Stream]$Image, [long]$Offset, [byte[]]$Bytes) {
    $Image.Position = $Offset
    $Image.Write($Bytes, 0, $Bytes.Length)
}

$mbr = [IO.File]::ReadAllBytes((Join-Path $build 'mbr.bin'))
$loader = [IO.File]::ReadAllBytes((Join-Path $build 'loader.bin'))
$kernel = [IO.File]::ReadAllBytes((Join-Path $build 'kernel.bin'))
if ($mbr.Length -ne $sector -or $loader.Length -ne 8 * $sector -or
    $kernel.Length -lt 1 -or $kernel.Length -gt 1024 * $sector) {
    throw 'Unexpected boot component size.'
}
if (!$Replace -and ((Test-Path -LiteralPath $flat) -or (Test-Path -LiteralPath $descriptor))) {
    throw 'Move the existing VMware disk files before installing a new image.'
}

$nodes = [Collections.Generic.List[object]]::new()
$nodes.Add($null)
$nodes.Add(@{Name = ''; Type = 2; Parent = 1; Data = [byte[]]@()})
$nodes.Add(@{Name = 'bin'; Type = 2; Parent = 1; Data = [byte[]]@()})
$nodes.Add(@{Name = 'etc'; Type = 2; Parent = 1; Data = [byte[]]@()})
$initTable = [IO.File]::ReadAllBytes((Join-Path $project 'etc/inittab'))
$nodes.Add(@{Name = 'inittab'; Type = 1; Parent = 3; Data = $initTable})
foreach ($source in Get-ChildItem -LiteralPath (Join-Path $project 'user') -Filter '*.c' | Sort-Object Name) {
    $name = $source.BaseName
    if ($name -eq 'lib') {
        continue
    }
    $binary = Join-Path $build "bin/$name"
    $nodes.Add(@{Name = $name; Type = 1; Parent = 2; Data = [IO.File]::ReadAllBytes($binary)})
}
if ($nodes.Count -gt $inodeCount) {
    throw 'Too many filesystem entries.'
}
$inodes = [IO.MemoryStream]::new((New-Object byte[] (16 * $sector)))
$table = [IO.BinaryWriter]::new($inodes)
for ($id = 1; $id -lt $nodes.Count; ++$id) {
    $node = $nodes[$id]
    if ($node.Name.Length -gt 47 -or $node.Data.Length -gt ($fileSectors * $sector)) {
        throw "Filesystem entry exceeds format limits: $($node.Name)"
    }
    $inodes.Position = $id * 64
    $table.Write([uint32]$node.Type)
    $table.Write([uint32]$node.Parent)
    $table.Write([uint32]$node.Data.Length)
    $table.Write([uint32]0)
    $table.Write([Text.Encoding]::ASCII.GetBytes($node.Name))
}
$inodeBytes = $inodes.ToArray()
$table.Dispose()

$image = [IO.File]::Open($vhd, 'Open', 'ReadWrite', 'None')
try {
    $footer = New-Object byte[] $sector
    if ($image.Length -ne ($diskSize + $sector)) {
        throw 'Expected the DiskPart-created fixed 32 MiB VHD.'
    }
    $image.Position = $diskSize
    $null = $image.Read($footer, 0, $footer.Length)
    if ([Text.Encoding]::ASCII.GetString($footer, 0, 8) -ne 'conectix' -or $footer[63] -ne 2) {
        throw 'Expected a fixed VHD footer.'
    }

    $paddedKernel = New-Object byte[] ([int]([Math]::Ceiling($kernel.Length / $sector) * $sector))
    [Array]::Copy($kernel, $paddedKernel, $kernel.Length)
    Write-At $image 0 $mbr
    Write-At $image $sector $loader
    Write-At $image (9 * $sector) $paddedKernel

    $super = [IO.MemoryStream]::new((New-Object byte[] $sector))
    $fields = [IO.BinaryWriter]::new($super)
    foreach ($word in @(0x3153464f, 1, $inodeCount, $dataStart, $fileSectors, $swapLba, $swapSlots)) {
        $fields.Write([uint32]$word)
    }
    Write-At $image ($fsLba * $sector) ($super.ToArray())
    $fields.Dispose()
    Write-At $image (($fsLba + 1) * $sector) $inodeBytes
    for ($id = 1; $id -lt $nodes.Count; ++$id) {
        $node = $nodes[$id]
        if ($node.Type -eq 1 -and $node.Data.Length) {
            Write-At $image (($fsLba + $dataStart + $id * $fileSectors) * $sector) $node.Data
        }
    }
    $image.Flush()

    $extentMode = if ($Replace) { 'Create' } else { 'CreateNew' }
    $extent = [IO.File]::Open($flat, $extentMode, 'Write', 'None')
    try {
        $image.Position = 0
        $buffer = New-Object byte[] 65536
        $remaining = $diskSize
        while ($remaining -gt 0) {
            $read = $image.Read($buffer, 0, [Math]::Min($buffer.Length, $remaining))
            if (!$read) {
                throw 'Unexpected end of VHD.'
            }
            $extent.Write($buffer, 0, $read)
            $remaining -= $read
        }
    } finally {
        $extent.Dispose()
    }
} finally {
    $image.Dispose()
}

$content = @'
# Disk DescriptorFile
version=1
CID=51534f32
parentCID=ffffffff
createType="monolithicFlat"

RW 65536 FLAT "os-flat.vmdk" 0

ddb.adapterType = "ide"
ddb.geometry.cylinders = "65"
ddb.geometry.heads = "16"
ddb.geometry.sectors = "63"
'@
[IO.File]::WriteAllText($descriptor, $content + [Environment]::NewLine, [Text.Encoding]::ASCII)
Write-Output $descriptor
