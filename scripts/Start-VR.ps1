param([switch]$CheckRuntime,[switch]$Settings)
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot
if ($Settings) { & "$PSScriptRoot\LOTDVRSettings.exe"; exit $LASTEXITCODE }
function Read-VrValue([string]$key,[string]$fallback) {
    $inside=$false
    foreach($line in [IO.File]::ReadAllLines((Join-Path $PSScriptRoot 'lotdvr.ini'))) {
        $text=$line.Trim()
        if($text -match '^\[(.+)\]$'){$inside=($Matches[1] -eq 'VR');continue}
        if($inside -and $text -match '^([^;#=]+)=(.*)$' -and $Matches[1].Trim() -eq $key){return $Matches[2].Trim().Trim('"')}
    }
    return $fallback
}
if ($CheckRuntime) { & "$PSScriptRoot\LOTDVRHost.exe" --check; exit $LASTEXITCODE }
$game = Read-VrValue 'GameExecutable' ''
if (-not $game) { throw 'Select LOTD.exe in VR-Settings.cmd before launching the game.' }
if (-not (Test-Path -LiteralPath $game -PathType Leaf)) { throw "Game not found: $game" }
$expectedGame='FD44B1CA8565519F3B368C59DC5DCBC7D88ED90C0385D0B9EEE7D6ADC8A88718'
$expectedRenderer='F1AC386CC303A6DAD4F9D0527DF9A5FE6FE54939823F3FA423C53E3652191013'
$renderer=Join-Path (Split-Path $game) 'D3DDrv.dll'
$engine=Join-Path (Split-Path $game) 'Engine.dll'
$core=Join-Path (Split-Path $game) 'Core.dll'
$expectedCore='6E8F6FD5490B1D4142CCFA44EFE419D123BAD64E346C90DFA6CDE750505C2A28'
$expectedEngine='7AE4F5C0281E801D21BC8F4564713B24F84CCEE39E892B96B67109BC66BC9386'
if ((Get-FileHash -LiteralPath $game -Algorithm SHA256).Hash -ne $expectedGame -or -not (Test-Path -LiteralPath $renderer) -or (Get-FileHash -LiteralPath $renderer -Algorithm SHA256).Hash -ne $expectedRenderer -or -not (Test-Path -LiteralPath $engine) -or (Get-FileHash -LiteralPath $engine -Algorithm SHA256).Hash -ne $expectedEngine -or -not (Test-Path -LiteralPath $core) -or (Get-FileHash -LiteralPath $core -Algorithm SHA256).Hash -ne $expectedCore) { throw 'Game version mismatch: this prototype requires the tested LOTD.exe, Core.dll, Engine.dll and D3DDrv.dll.' }
if (Get-Process -Name LOTD -ErrorAction SilentlyContinue) { throw 'LOTD is already running. Close it before starting the experiment.' }
$pidFile = Join-Path $env:TEMP ('lotd-vr-' + [guid]::NewGuid().ToString('N') + '.pid')
$env:FFVR_CAPTURE = '1'
$env:FFVR_CONFIG = Join-Path $PSScriptRoot 'lotdvr.ini'
try {
    & "$PSScriptRoot\LOTDVRLauncher.exe" $game --pid-file $pidFile
    if ($LASTEXITCODE -ne 0) { throw "Game launcher failed ($LASTEXITCODE)." }
    $gameId = [int](Get-Content -LiteralPath $pidFile -Raw)
    Write-Host 'Starting VR. Right stick: turn; click: recenter. Left stick click: toggle run. Hold right grip: weapons; stick: select; release grip: equip; A: page; B: cancel. Melee: swing or left/right trigger for stock weak/strong attack. F8: fallback.'
    & "$PSScriptRoot\LOTDVRHost.exe" --game-pid $gameId
    if ($LASTEXITCODE -ne 0) { throw "OpenXR host exited with code $LASTEXITCODE. The game may still be running." }
} finally {
    Remove-Item -LiteralPath $pidFile -ErrorAction SilentlyContinue
}
