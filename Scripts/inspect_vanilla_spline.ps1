# Runs inspect_vanilla_spline.py headlessly. Needs the editor target built (C:\SF\scripts\build-editor.ps1).
$engine  = "C:\Program Files\Unreal Engine - CSS\Engine\Binaries\Win64"
$project = "C:\SF\SML\FactoryGame.uproject"
$log     = "C:\SF\SML\Saved\Logs\CTN-inspect.log"

& "$engine\UnrealEditor-Cmd.exe" $project -run=pythonscript "-script=$PSScriptRoot\inspect_vanilla_spline.py" `
    -unattended -nosplash -NoLogTimes "-abslog=$log" | Out-Null
$code = $LASTEXITCODE
Select-String -Path $log -Pattern "CTN-INSPECT: |LogPython: Error|CargoTubeNetwork.*(transitioned|Plugin_Missing|ErrorRegistering)" | ForEach-Object { $_.Line }
Write-Host "exit $code, log: $log"
exit $code
