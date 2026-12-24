[CmdletBinding()]
param(
    [string]$ToolPrefix = 'i686-elf-',
    [string]$Nasm = 'nasm',
    [string]$Clang = '',
    [string]$Linker = '',
    [string]$Objcopy = '',
    [string]$Nm = ''
)

$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
$build = Join-Path $project 'build'
$programDir = Join-Path $build 'bin'
New-Item -ItemType Directory -Force -Path $build, $programDir | Out-Null

# 调用编译、汇编或链接工具，退出码非0则停止构建
function Invoke-Tool([string]$Tool, [string[]]$ToolArguments) {
    & $Tool @ToolArguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Tool exited with code $LASTEXITCODE"
    }
}

# 从nm输出中按符号名取十六进制地址
function Find-Symbol([string[]]$Symbols, [string]$Name) {
    foreach ($line in $Symbols) {
        $parts = $line -split '\s+'
        if ($parts[0] -eq $Name) {
            return [Convert]::ToUInt32($parts[2], 16)
        }
    }
    throw "Missing symbol $Name"
}

$cc = "${ToolPrefix}gcc"
$ld = if ($Linker) { $Linker } else { "${ToolPrefix}ld" }
$symbolTool = if ($Nm) { $Nm } else { "${ToolPrefix}nm" }
$copyTool = if ($Objcopy) { $Objcopy } else { "${ToolPrefix}objcopy" }
# 生成32位x86代码，入口和内存函数由系统提供，不使用宿主机启动代码
$flags = @(
    '-std=c11', '-m32', '-march=i486', '-Os', '-ffreestanding', '-fno-builtin',
    '-fno-pic', '-fno-pie', '-fno-stack-protector', '-fno-asynchronous-unwind-tables',
    '-fno-unwind-tables', '-fno-ident', '-fno-common', '-msoft-float', '-mno-mmx',
    '-mno-sse',
    '-Wall', '-Wextra', '-Wno-unused-parameter', '-I', (Join-Path $project 'include')
)
# Clang指定目标架构，GCC使用交叉编译工具前缀，两者均按4字节对齐栈
if ($Clang) {
    $cc = $Clang
    $flags += @('--target=i386-unknown-none-elf', '-mstack-alignment=4')
} else {
    $flags += @('-mpreferred-stack-boundary=2', '-mincoming-stack-boundary=2')
}

# 编译公共内存函数，内核和各用户程序分别链接memory.o
$memory = Join-Path $build 'memory.o'
Invoke-Tool $cc ($flags + @('-c', (Join-Path $project 'common/memory.c'), '-o', $memory))
$kernelObjects = @($memory)
# 将内核汇编入口和各C模块编译成ELF32目标文件
$entry = Join-Path $build 'kernel-entry.o'
Invoke-Tool $Nasm @('-f', 'elf32', (Join-Path $project 'kernel/entry.asm'), '-o', $entry)
$kernelObjects += $entry
foreach ($source in Get-ChildItem -LiteralPath (Join-Path $project 'kernel') -Filter '*.c') {
    $obj = Join-Path $build ("kernel-" + $source.BaseName + '.o')
    Invoke-Tool $cc ($flags + @('-c', $source.FullName, '-o', $obj))
    $kernelObjects += $obj
}
$kernelElf = Join-Path $build 'kernel.elf'
$kernelBin = Join-Path $build 'kernel.bin'
# 按kernel/link.ld指定的地址链接，再去掉ELF头生成平坦映像
Invoke-Tool $ld (@('-m', 'elf_i386', '-T', (Join-Path $project 'kernel/link.ld'), '-o', $kernelElf) + $kernelObjects)
Invoke-Tool $copyTool @('-O', 'binary', $kernelElf, $kernelBin)
# 将内核长度向上取整为扇区数，暂存区[0x10000, 0x90000)最多放1024个扇区
$sectors = [int][Math]::Ceiling((Get-Item -LiteralPath $kernelBin).Length / 512)
if ($sectors -lt 1 -or $sectors -gt 1024) {
    throw 'The kernel must fit between the BIOS staging address and 0x90000.'
}
# MBR和loader直接生成二进制文件，内核扇区数传给loader
Invoke-Tool $Nasm @('-f', 'bin', (Join-Path $project 'boot/mbr.asm'), '-o', (Join-Path $build 'mbr.bin'))
Invoke-Tool $Nasm @('-f', 'bin', "-DKERNEL_SECTORS=$sectors",
    (Join-Path $project 'boot/loader.asm'), '-o', (Join-Path $build 'loader.bin'))

$userDir = Join-Path $project 'user'
$crt = Join-Path $build 'user-start.o'
$lib = Join-Path $build 'user-lib.o'
Invoke-Tool $Nasm @('-f', 'elf32', (Join-Path $userDir 'start.asm'), '-o', $crt)
Invoke-Tool $cc ($flags + @('-c', (Join-Path $userDir 'lib.c'), '-o', $lib))
# 除lib.c外，每个用户程序单独链接入口代码、用户库和公共内存函数
foreach ($source in Get-ChildItem -LiteralPath $userDir -Filter '*.c') {
    if ($source.BaseName -eq 'lib') {
        continue
    }
    $name = $source.BaseName
    $obj = Join-Path $build "user-$name.o"
    $elf = Join-Path $build "user-$name.elf"
    $bin = Join-Path $build "user-$name.bin"
    Invoke-Tool $cc ($flags + @('-c', $source.FullName, '-o', $obj))
    Invoke-Tool $ld @('-m', 'elf_i386', '-T', (Join-Path $userDir 'link.ld'), '-o', $elf, $crt, $lib, $memory, $obj)
    Invoke-Tool $copyTool @('-O', 'binary', $elf, $bin)
    # 从链接符号取程序入口、只读区长度和包含BSS的内存长度
    $symbols = @(Invoke-Tool $symbolTool @('-P', '--defined-only', $elf))
    $base = [uint32]0x40000000
    $entryPoint = Find-Symbol $symbols '_user_start'
    $textSize = (Find-Symbol $symbols '__text_end') - $base
    $memorySize = (Find-Symbol $symbols '__image_end') - $base
    $payload = [IO.File]::ReadAllBytes($bin)
    if ($payload.Length -gt (16384 - 32) -or $payload.Length -gt $memorySize -or
        $textSize -gt $payload.Length -or $memorySize -gt 8MB -or
        $name -cnotmatch '^[a-zA-Z0-9_.-]{1,47}$' -or $name -in @('.', '..')) {
        throw "Invalid executable layout or program name for $name"
    }
    # 按exec_header的字段顺序写入32字节OEX1头，再写程序映像
    $writer = [IO.BinaryWriter]::new([IO.File]::Create((Join-Path $programDir $name)))
    try {
        foreach ($word in @(0x3158454f, $entryPoint, $payload.Length, $memorySize, $textSize, 0, 0, 0)) {
            $writer.Write([uint32]$word)
        }
        $writer.Write($payload)
    } finally {
        $writer.Dispose()
    }
}
