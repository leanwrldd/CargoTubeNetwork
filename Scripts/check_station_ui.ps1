# Runs check_station_ui.py headlessly: checks the vanilla widget names the station window relies on.
# Creates no assets. Needs the editor target built (C:\SF\scripts\build-editor.ps1).
$engine  = "C:\Program Files\Unreal Engine - CSS\Engine\Binaries\Win64"
$project = "C:\SF\SML\FactoryGame.uproject"
$log     = "C:\SF\SML\Saved\Logs\CTN-check-ui.log"

& "$engine\UnrealEditor-Cmd.exe" $project -run=pythonscript "-script=$PSScriptRoot\check_station_ui.py" `
    -unattended -nosplash -NoLogTimes "-abslog=$log" | Out-Null
$code = $LASTEXITCODE
Select-String -Path $log -Pattern "CTN-UI: |LogPython: Error" | ForEach-Object { $_.Line }
Write-Host "exit $code, log: $log"
exit $code
