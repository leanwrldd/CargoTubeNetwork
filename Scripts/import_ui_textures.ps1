# Runs import_ui_textures.py headlessly. Needs the editor target built (C:\SF\scripts\build-editor.ps1).
$engine  = "C:\Program Files\Unreal Engine - CSS\Engine\Binaries\Win64"
$project = "C:\SF\SML\FactoryGame.uproject"
$log     = "C:\SF\SML\Saved\Logs\CTN-import-ui.log"

& "$engine\UnrealEditor-Cmd.exe" $project -run=pythonscript "-script=$PSScriptRoot\import_ui_textures.py" `
    -unattended -nosplash -NoLogTimes "-abslog=$log" | Out-Null
$code = $LASTEXITCODE
Select-String -Path $log -Pattern "CTN: |LogPython: Error|CargoTubeNetwork.*(transitioned|Plugin_Missing|ErrorRegistering)" | ForEach-Object { $_.Line }
Write-Host "exit $code, log: $log"
exit $code
