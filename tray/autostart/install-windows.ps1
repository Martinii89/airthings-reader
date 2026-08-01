param(
    [Parameter(Mandatory = $true)]
    [string]$Binary
)

$startup = [Environment]::GetFolderPath('Startup')
$shortcutPath = Join-Path $startup 'Airthings Wave Plus Tray.lnk'
$shell = New-Object -ComObject WScript.Shell
$shortcut = $shell.CreateShortcut($shortcutPath)
$shortcut.TargetPath = (Resolve-Path $Binary).Path
$shortcut.WorkingDirectory = Split-Path $shortcut.TargetPath
$shortcut.Description = 'Airthings Wave Plus system tray'
$shortcut.Save()

Write-Host "Created $shortcutPath"
