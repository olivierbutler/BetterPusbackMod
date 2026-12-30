param([Parameter(Mandatory=$true)][ValidateSet('oracle','candidate')][string]$Side)
$ErrorActionPreference = 'Stop'
# Only this PowerShell process and its test children are affected.
$root = Split-Path -Parent $PSCommandPath
$exe = Join-Path $root "win-x64/$Side.exe"
if (!(Test-Path -LiteralPath $exe -PathType Leaf)) { throw "Missing $exe" }
if (Test-Path -LiteralPath '\__bpb_static_tls__') { throw 'Logical prefix unexpectedly exists' }
foreach ($key in @('OPENSSL_CONF','OPENSSL_CONF_INCLUDE','OPENSSL_MODULES','OPENSSL_ENGINES')) {
    [Environment]::SetEnvironmentVariable($key, $null, 'Process')
}
& $exe default
if ($LASTEXITCODE -ne 0) { throw "default test failed: $LASTEXITCODE" }
$env:OPENSSL_CONF = Join-Path $root 'override.cnf'
& $exe override
if ($LASTEXITCODE -ne 0) { throw "override test failed: $LASTEXITCODE" }
