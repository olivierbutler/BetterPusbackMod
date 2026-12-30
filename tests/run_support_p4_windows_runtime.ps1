param(
    [Parameter(Mandatory=$true)][string]$Build,
    [Parameter(Mandatory=$true)][string]$Source,
    [Parameter(Mandatory=$true)][string]$Fixtures
)
$ErrorActionPreference = 'Stop'

function Trace([string]$Exe, [string[]]$Arguments) {
    $result = & (Join-Path $Build $Exe) @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Exe failed ($LASTEXITCODE)" }
    return ,@($result)
}

function Compare-Trace([string]$Oracle, [string]$Support, [string[]]$Arguments) {
    $a = Trace $Oracle $Arguments
    $b = Trace $Support $Arguments
    if ([string]::Join("`n", $a) -cne [string]::Join("`n", $b)) {
        throw "$Oracle / $Support traces differ on $($Arguments[0])"
    }
    return $a.Count
}

Trace 'glew-test.exe' @()
Trace 'riff-test.exe' @()
$assets = @(Get-ChildItem (Join-Path $Source 'data') -Recurse -Filter *.opus | Sort-Object FullName) +
          @(Get-ChildItem (Join-Path $Source 'objects\tugs') -Recurse -Filter *.wav | Sort-Object FullName)
if ($assets.Count -ne 356) { throw "Unexpected asset count $($assets.Count)" }
# Windows command lines are size-limited; both executables use identical batches.
$lines = 0
for ($i=0; $i -lt $assets.Count; $i+=20) {
    $batch = @($assets[$i..([Math]::Min($i+19,$assets.Count-1))] | ForEach-Object {$_.FullName})
    $lines += Compare-Trace 'oracle.exe' 'support.exe' $batch
}
Write-Output "Windows: $($assets.Count) assets, $lines equal trace lines"
foreach ($asset in @($assets[0].FullName, $assets[-1].FullName, (Join-Path $Fixtures 'mono.mp3'))) {
    $null = Trace 'support.exe' @('--failure-path', $asset)
}
$null = Trace 'support.exe' @('--incompatible-links', (Join-Path $Fixtures 'mixed-links.opus'))
Write-Output 'Private context, switch/restore/upload failures and mixed Opus links passed'
$cases = @(
    @('mono.mp3', '92160', '1', '44100'),
    @('stereo.mp3', '2695680', '2', '48000'),
    @('lsf.mp3', '47232', '1', '22050'),
    @('lsf8.mp3', '18432', '1', '8000')
)
foreach ($case in $cases) {
    $args = @((Join-Path $Fixtures $case[0]), $case[1], $case[2], $case[3])
    $null = Compare-Trace 'mp3-oracle.exe' 'mp3-test.exe' $args
    Trace 'mp3-test.exe' $args
}
