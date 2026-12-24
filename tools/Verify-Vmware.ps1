[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Vmrun,
    [string]$PipeName = 'os32'
)

$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
$vmx = Join-Path $project 'build/os.vmx'
$log = Join-Path $project 'build/verification.log'
$script:transcript = [Text.StringBuilder]::new()
$pipe = [IO.Pipes.NamedPipeClientStream]::new('.', $PipeName, [IO.Pipes.PipeDirection]::InOut,
    [IO.Pipes.PipeOptions]::Asynchronous)
$script:buffer = New-Object byte[] 4096
$script:pendingRead = $null

function Read-Prompt([int]$TimeoutSeconds = 30) {
    $output = [Text.StringBuilder]::new()
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.Elapsed.TotalSeconds -lt $TimeoutSeconds) {
        if (!$script:pendingRead) {
            $script:pendingRead = $pipe.ReadAsync($script:buffer, 0, $script:buffer.Length)
        }
        if (!$script:pendingRead.Wait(50)) {
            continue
        }
        $count = $script:pendingRead.Result
        $script:pendingRead = $null
        if (!$count) {
            throw 'VMware closed the serial pipe.'
        }
        $text = [Text.Encoding]::ASCII.GetString($script:buffer, 0, $count)
        $null = $script:transcript.Append($text)
        $null = $output.Append($text)
        if ($output.ToString().EndsWith('os> ')) {
            return $output.ToString()
        }
    }
    throw "Timed out waiting for the shell prompt. Output: $output"
}

function Run-Command([string]$Command, [string]$Expected) {
    $bytes = [Text.Encoding]::ASCII.GetBytes($Command + "`n")
    $pipe.Write($bytes, 0, $bytes.Length)
    $pipe.Flush()
    $response = Read-Prompt
    Write-Output $response
    if ($response -notmatch $Expected -or $response -match 'FAIL|PANIC|exception|error -') {
        throw "Verification failed for '$Command'."
    }
}

try {
    & $Vmrun -T ws start $vmx nogui
    if ($LASTEXITCODE) {
        throw 'VMware could not start OS32.'
    }
    $pipe.Connect(15000)
    $boot = Read-Prompt
    Write-Output $boot
    if ($boot -notmatch 'buddy PASS') {
        throw 'Build with -SelfTest to verify buddy splitting and coalescing.'
    }
    Run-Command 'ps' '0 -1 ready'
    Run-Command 'run proctest' 'proctest PASS'
    Run-Command 'run syncdemo' 'readers/writer PASS'
    Run-Command 'run deadlock' 'deadlock PASS'
    Run-Command 'run vmtest' 'vmtest PASS'
    Run-Command 'mkdir /verify' 'os> '
    Run-Command 'cd /verify' 'os> '
    Run-Command 'pwd' '/verify'
    Run-Command 'append note hello-os32' 'os> '
    Run-Command 'cat note' 'hello-os32'
    Run-Command 'ls .' 'note 10'
    Run-Command 'rm note' 'os> '
    Run-Command 'cd /' 'os> '
    Run-Command 'rm /verify' 'os> '
    Run-Command 'run vmtest' 'vmtest PASS'
    Run-Command 'ps' '0 -1 ready'
    Run-Command 'append /persist reboot-ok' 'os> '
    $pipe.Dispose()
    & $Vmrun -T ws reset $vmx hard
    if ($LASTEXITCODE) {
        throw 'VMware could not reboot OS32.'
    }
    $pipe = [IO.Pipes.NamedPipeClientStream]::new('.', $PipeName, [IO.Pipes.PipeDirection]::InOut,
        [IO.Pipes.PipeOptions]::Asynchronous)
    $script:pendingRead = $null
    $pipe.Connect(15000)
    Write-Output (Read-Prompt)
    Run-Command 'cat /persist' 'reboot-ok'
    Run-Command 'rm /persist' 'os> '
    $null = $script:transcript.AppendLine('VMware verification PASS')
    Write-Output 'VMware verification PASS'
} finally {
    [IO.File]::WriteAllText($log, $script:transcript.ToString())
    $pipe.Dispose()
}
