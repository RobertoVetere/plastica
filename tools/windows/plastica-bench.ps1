# Plastica on QNX OS 8.0 - measurement run on a Windows PC with hardware virtualisation (WHPX).
# Boots the QNX image with QEMU, plays the whole story (lesson, five attacks, rollback, re-teach) and records
# every telemetry line to results\telemetry.jsonl. Send that file back: it becomes the measurements and the video.
# Requirements: QEMU for Windows (winget install SoftwareFreedomConservancy.QEMU) and the Windows feature
# "Windows Hypervisor Platform" enabled (Turn Windows features on or off). No admin rights needed to run.
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $here
$qemu = (Get-Command qemu-system-x86_64.exe -ErrorAction SilentlyContinue).Source
if (-not $qemu) { $qemu = "C:\Program Files\qemu\qemu-system-x86_64.exe" }
if (-not (Test-Path $qemu)) { Write-Host "QEMU not found. Install it: winget install SoftwareFreedomConservancy.QEMU"; pause; exit 1 }
New-Item -ItemType Directory -Force -Path results | Out-Null
$accel = @("-accel", "whpx,kernel-irqchip=off", "-cpu", "max")
Write-Host "Booting QNX OS 8.0 with Windows Hypervisor Platform..."
$qargs = $accel + @("-smp", "2", "-m", "1G", "-drive", "file=image\disk-qemu.vmdk,if=ide,id=drv0",
  "-netdev", "user,id=net0,hostfwd=tcp:127.0.0.1:7777-:7777", "-device", "virtio-net-pci,netdev=net0",
  "-kernel", "image\ifs.bin", "-serial", "file:results\console.log", "-display", "none")
$p = Start-Process -FilePath $qemu -ArgumentList $qargs -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 3
if ($p.HasExited) {
  Write-Host "WHPX not available, falling back to software emulation (timings will not be representative)."
  $qargs = @("-cpu", "max") + $qargs[4..($qargs.Length - 1)]
  $p = Start-Process -FilePath $qemu -ArgumentList $qargs -PassThru -WindowStyle Hidden
  "tcg" | Out-File results\accel.txt
} else { "whpx" | Out-File results\accel.txt }

$client = $null
for ($i = 0; $i -lt 120 -and -not $client; $i++) {
  try { $client = New-Object System.Net.Sockets.TcpClient("127.0.0.1", 7777) } catch { Start-Sleep -Seconds 2 }
}
if (-not $client) { Write-Host "QNX did not come up. See results\console.log"; Stop-Process -Id $p.Id; pause; exit 1 }
$stream = $client.GetStream()
$reader = New-Object System.IO.StreamReader($stream)
$writer = New-Object System.IO.StreamWriter($stream)
$writer.AutoFlush = $true
$out = [System.IO.StreamWriter]::new("$here\results\telemetry.jsonl", $false)
function Record([int]$seconds) {
  $end = (Get-Date).AddSeconds($seconds)
  while ((Get-Date) -lt $end) { $line = $reader.ReadLine(); if ($line) { $out.WriteLine($line) } }
  $out.Flush()
}
function Step([string]$cmd, [int]$seconds, [string]$label) {
  Write-Host ("{0,-55} ({1} s)" -f $label, $seconds)
  if ($cmd) { $writer.WriteLine($cmd) }
  Record $seconds
}
Write-Host "Connected. Running the story (about 6 minutes). Do not close this window."
Step "" 60 "baseline: factory model"
Step "teach" 40 "honest lesson: 20 labelled windows"
Step "" 45 "after promotion"
Step "teach poison" 15 "attack: poisoned lesson"
Step "teach mislabel" 15 "attack: mislabelled lesson"
Step "teach corrupt" 10 "attack: corrupted candidate"
Step "teach runaway" 30 "attack: runaway learner"
Step "kill inferd" 12 "attack: inference process killed"
Step "hog on" 45 "attack: noisy neighbour on every CPU"
Step "hog off" 2 "noisy neighbour off"
Step "rollback" 20 "rollback"
Step "teach" 40 "re-teach"
$out.Close()
$client.Close()
Stop-Process -Id $p.Id -ErrorAction SilentlyContinue
Get-CimInstance Win32_Processor | Select-Object Name, NumberOfCores, NumberOfLogicalProcessors | Out-File results\cpu.txt
Compress-Archive -Force -Path results\* -DestinationPath "$here\plastica-results.zip"
Write-Host ""
Write-Host "Done. Send this file back: $here\plastica-results.zip"
pause
