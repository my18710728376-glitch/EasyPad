# Startup memory regression check for EasyPad.
# Launches the app, waits for the UI to settle, samples memory, and compares
# the private commit size against a machine-local baseline.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\check-startup-memory.ps1 `
#       -Exe build\msvc\src\app\EasyPad.exe
#   ... -UpdateBaseline      # record the current run as the new baseline
#   ... -Tolerance 0.15      # allow 15% growth before failing (default)

param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [string]$Baseline = "",
    [double]$Tolerance = 0.15,
    [switch]$UpdateBaseline,
    [int]$WarmupSeconds = 6,
    [int]$Samples = 5
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $Exe)) {
    Write-Error "Executable not found: $Exe"
    exit 2
}
if ([string]::IsNullOrWhiteSpace($Baseline)) {
    $Baseline = Join-Path $PSScriptRoot "memory-baseline.json"
}

$process = Start-Process -FilePath (Resolve-Path $Exe) -PassThru
try {
    Start-Sleep -Seconds $WarmupSeconds

    $maxPrivate = 0.0
    $maxWorkingSet = 0.0
    for ($i = 0; $i -lt $Samples; $i++) {
        if ($process.HasExited) {
            throw "EasyPad exited during measurement (code $($process.ExitCode))"
        }
        $process.Refresh()
        $privateMb = $process.PrivateMemorySize64 / 1MB
        $workingSetMb = $process.WorkingSet64 / 1MB
        if ($privateMb -gt $maxPrivate) { $maxPrivate = $privateMb }
        if ($workingSetMb -gt $maxWorkingSet) { $maxWorkingSet = $workingSetMb }
        Start-Sleep -Milliseconds 700
    }

    $gpuMb = 0.0
    try {
        $gpuBytes = 0.0
        $gpuSamples = (Get-Counter '\GPU Process Memory(*)\Total Committed' -ErrorAction Stop).CounterSamples
        foreach ($sample in $gpuSamples) {
            if ($sample.InstanceName -like "pid_$($process.Id)_*") {
                $gpuBytes += $sample.CookedValue
            }
        }
        $gpuMb = $gpuBytes / 1MB
    }
    catch {
        # GPU counters are optional (unavailable on some systems / sessions).
    }

    $privateMb = [math]::Round($maxPrivate, 2)
    $workingSetMb = [math]::Round($maxWorkingSet, 2)
    $gpuMb = [math]::Round($gpuMb, 2)
    Write-Output ("Startup memory: private={0} MB, workingSet={1} MB, gpuCommitted={2} MB" -f $privateMb, $workingSetMb, $gpuMb)

    if ((Test-Path $Baseline) -and -not $UpdateBaseline) {
        $baselineData = Get-Content -Path $Baseline -Raw | ConvertFrom-Json
        $limit = [double]$baselineData.privateMb * (1.0 + $Tolerance)
        if ($privateMb -gt $limit) {
            Write-Output ("FAIL: private memory {0} MB exceeds baseline {1} MB (+{2}% tolerance, limit {3} MB)" -f `
                $privateMb, $baselineData.privateMb, ($Tolerance * 100), ([math]::Round($limit, 2)))
            exit 1
        }
        Write-Output ("PASS: within baseline {0} MB (+{1}% tolerance)" -f $baselineData.privateMb, ($Tolerance * 100))
        exit 0
    }

    $record = [ordered]@{
        privateMb      = $privateMb
        workingSetMb   = $workingSetMb
        gpuCommittedMb = $gpuMb
        recordedAt     = (Get-Date).ToString("s")
        note           = "Machine-local baseline. Regenerate with -UpdateBaseline after intentional memory changes."
    }
    $record | ConvertTo-Json | Set-Content -Path $Baseline -Encoding UTF8
    Write-Output "Baseline written to $Baseline"
    exit 0
}
finally {
    if ($process -and -not $process.HasExited) {
        Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
    }
}
