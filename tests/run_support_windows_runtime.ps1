param(
    [Parameter(Mandatory=$true)][string]$Build,
    [Parameter(Mandatory=$true)][string]$Source,
    [switch]$Release
)
$ErrorActionPreference = 'Stop'

function Trace([string]$Exe, [string[]]$Arguments) {
    $result = & (Join-Path $Build $Exe) @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Exe failed ($LASTEXITCODE)" }
    return ,@($result)
}

function Compare-Trace([string]$Label, [string]$Oracle, [string]$Support,
                       [string[]]$Arguments) {
    $a = Trace $Oracle $Arguments
    $b = Trace $Support $Arguments
    if ([string]::Join("`n", $a) -cne [string]::Join("`n", $b)) {
        throw "$Label traces differ"
    }
    Write-Output "$Label`: $($a.Count) equal lines"
}

Compare-Trace 'C ABI' 'abi-oracle.exe' 'abi-support.exe' @()
Compare-Trace 'C++ ABI' 'abi-oracle-cxx.exe' 'abi-support-cxx.exe' @()
Compare-Trace 'support differential' 'support_differential-oracle.exe' `
    'support_differential-support.exe' @((Join-Path $Build 'fixture.acf'))
foreach ($keyFile in Get-ChildItem -LiteralPath $Build -Filter '*.keys') {
    $po = Join-Path $Source "data\po\$($keyFile.BaseName)\strings.po"
    Compare-Trace $keyFile.BaseName 'support_differential-oracle.exe' `
        'support_differential-support.exe' @($po, $keyFile.FullName)
}
Compare-Trace 'dataref differential' 'support_dataref_differential-oracle.exe' `
    'support_dataref_differential-support.exe' @()
foreach ($case in @('required-missing','read-only','invalid-type','nan','inf')) {
    $codes = @()
    foreach ($side in @('oracle','support')) {
        $process = Start-Process -FilePath (Join-Path $Build "support_dataref_differential-$side.exe") `
            -ArgumentList $case -NoNewWindow -Wait -PassThru
        $codes += $process.ExitCode
    }
    $expectedFail = !$Release -or $case -notin @('nan','inf')
    if ($codes[0] -ne $codes[1] -or ($codes[0] -ne 0) -ne $expectedFail) {
        throw "Dataref failure semantics differ: $case ($codes)"
    }
    Write-Output "dataref $case`: matching exit behavior"
}
Compare-Trace 'clock and log' 'support_clock_log-oracle.exe' 'support_clock_log-support.exe' @()
