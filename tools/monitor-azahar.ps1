param(
    [int]$Seconds = 0,
    [int]$IntervalMs = 1000,
    [switch]$Gpu
)
$ErrorActionPreference = 'SilentlyContinue'

$proc = Get-Process azahar | Sort-Object StartTime -Descending | Select-Object -First 1
if (-not $proc) {
    Write-Host 'Azahar process not found. Start Azahar with Rhythia3DS first.'
    exit 1
}
Write-Host "Monitoring Azahar PID $($proc.Id) - title: $($proc.MainWindowTitle)"
Write-Host 'FPS is shown in-game (bottom-right of the top screen). PresentMon support:'
$pm = Get-Command PresentMon -ErrorAction SilentlyContinue
if ($pm) { Write-Host "  PresentMon found at $($pm.Source) (not used automatically)" }
else { Write-Host '  PresentMon not found - use the in-game FPS counter.' }
Write-Host ''

$cores = [Environment]::ProcessorCount
$prevCpu = $proc.TotalProcessorTime
$prevTime = Get-Date
$elapsedTotal = 0

while ($true) {
    $p = Get-Process -Id $proc.Id -ErrorAction SilentlyContinue
    if (-not $p) { Write-Host 'Azahar exited.'; break }

    $now = Get-Date
    $dt = ($now - $prevTime).TotalSeconds
    $cpuPct = 0.0
    if ($dt -gt 0) {
        $cpuDelta = ($p.TotalProcessorTime - $prevCpu).TotalSeconds
        $cpuPct = 100.0 * $cpuDelta / $dt / $cores
    }
    $prevCpu = $p.TotalProcessorTime
    $prevTime = $now

    $ramMB = [math]::Round($p.WorkingSet64 / 1MB, 1)
    $privMB = [math]::Round($p.PrivateMemorySize64 / 1MB, 1)

    $gpuPctText = 'n/a (add -Gpu; note it samples only every ~60s on some systems)'
    if ($Gpu) {
        $gpuPctText = 'n/a'
        $samples = Get-Counter '\GPU Engine(*)\Utilization Percentage' -ErrorAction SilentlyContinue
        if ($samples) {
            $sum = 0.0
            foreach ($s in $samples.CounterSamples) {
                if ($s.InstanceName -match "^pid_$($p.Id)_") { $sum += $s.CookedValue }
            }
            $gpuPctText = ('{0:N1}%' -f $sum)
        }
    }

    $stamp = $now.ToString('HH:mm:ss')
    Write-Host ("{0}  RAM {1,8:N1} MB (private {2,8:N1} MB)  CPU {3,5:N1}%  GPU {4}" -f $stamp, $ramMB, $privMB, $cpuPct, $gpuPctText)

    $elapsedTotal += $IntervalMs
    if ($Seconds -gt 0 -and $elapsedTotal -ge $Seconds * 1000) { break }
    Start-Sleep -Milliseconds $IntervalMs
}
