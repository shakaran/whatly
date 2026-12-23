# Installs a downloaded Whatly .msi and opens Whatly again. Whatly runs this text
# with powershell.exe -Command, so: single quotes only, and no block comments.
# The Windows Build workflow runs the same file against two real installers.
param([int]$OldPid, [string]$Msi, [string]$Sha256, [string]$Exe, [string]$Account)
$ErrorActionPreference = 'Stop'
$code = 1
try {
  # The installer cannot replace files that are in use.
  Wait-Process -Id $OldPid -Timeout 60 -ErrorAction SilentlyContinue
  # Checked again here: time has passed since the download was verified.
  if ((Get-FileHash -LiteralPath $Msi -Algorithm SHA256).Hash -eq $Sha256) {
    $arguments = '/i', ([char]34 + $Msi + [char]34), '/passive', '/norestart'
    $installer = Start-Process -FilePath (Join-Path $env:SystemRoot 'System32\msiexec.exe') -ArgumentList $arguments -Wait -PassThru
    $code = $installer.ExitCode
  }
} catch { }
Remove-Item -LiteralPath (Split-Path -Parent $Msi) -Recurse -Force -ErrorAction SilentlyContinue
# Also after a refused permission: the version that was there is still there.
if ($Account) { Start-Process -FilePath $Exe -ArgumentList ('--profile=' + $Account) }
else { Start-Process -FilePath $Exe }
exit $code
