param(
    [Parameter(Mandatory = $true)]
    [string]$Binary,

    [Parameter(Mandatory = $true)]
    [string]$EnvFile
)

$startup = [Environment]::GetFolderPath('Startup')
$shortcutPath = Join-Path $startup 'Airthings Wave Plus Tray.lnk'
$shell = New-Object -ComObject WScript.Shell
$shortcut = $shell.CreateShortcut($shortcutPath)
$shortcut.TargetPath = (Resolve-Path $Binary).Path
$shortcut.Arguments = "--env-file `"$((Resolve-Path $EnvFile).Path)`""
$shortcut.WorkingDirectory = Split-Path $shortcut.TargetPath
$shortcut.Description = 'Airthings Wave Plus system tray'
$shortcut.Save()

Write-Host "Created $shortcutPath"
