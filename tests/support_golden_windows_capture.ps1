param([Parameter(Mandatory=$true)][string]$Plan)
$ErrorActionPreference = 'Stop'
foreach ($case in (Get-Content -LiteralPath $Plan -Raw | ConvertFrom-Json)) {
    $start = New-Object System.Diagnostics.ProcessStartInfo
    $start.FileName = $case.exe
    $start.Arguments = (($case.args | ForEach-Object { '"' + $_ + '"' }) -join ' ')
    $start.UseShellExecute = $false
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $process = [System.Diagnostics.Process]::Start($start)
    $errors = $process.StandardError.ReadToEndAsync()
    $out = [System.IO.File]::Create($case.output)
    try { $process.StandardOutput.BaseStream.CopyTo($out) }
    finally { $out.Dispose() }
    $process.WaitForExit()
    [System.IO.File]::WriteAllText($case.status, [string]$process.ExitCode)
    if (!$case.negative -and $process.ExitCode -ne 0) {
        throw "$($case.exe) failed ($($process.ExitCode)): $($errors.Result)"
    }
    $process.Dispose()
}
