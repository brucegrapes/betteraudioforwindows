# Called by package.cmd: exe + dashboard + license + short readme -> build\release\<name>.zip and its SHA-256.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$ver = (Get-Item "$root\dist\BetterAudioForWindows.exe").VersionInfo.ProductVersion
$name = "BetterAudioForWindows-$ver-portable"
$out = "$root\build\release"
$stage = "$out\$name"
$zip = "$out\$name.zip"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
if (Test-Path $zip) { Remove-Item -Force $zip }
New-Item -ItemType Directory -Force "$stage\ui", "$stage\demo" | Out-Null
Copy-Item "$root\dist\BetterAudioForWindows.exe" $stage
foreach ($f in 'index.html', 'app.css', 'app.js', 'demo.css', 'demo.js', 'logo-mark.png') { Copy-Item "$root\dist\ui\$f" "$stage\ui" }
Copy-Item "$root\demo\score.txt", "$root\demo\MUSIC.txt", "$root\demo\*.flac" "$stage\demo"
Copy-Item "$root\LICENSE" "$stage\LICENSE.txt"
@"
BetterAudioForWindows $ver (portable)

Plays the stereo sound of your apps on a 5.1 speaker setup.
Needs Windows 11, or Windows 10 build 20348 or later, and an output set to 5.1.

1. Extract the whole folder to a place of your own. The exe needs the ui and demo folders next to it.
2. Run BetterAudioForWindows.exe. It is not code-signed, so Windows may warn about an unknown publisher.
3. Play a video. The speaker icon in the notification area opens the dashboard.
   Ctrl+Alt+U turns upmixing on and off.
4. Press Demo at the top of the dashboard to hear your speakers. Start with the volume low: it ends loud.

Nothing is installed and no driver is touched. Settings are stored in the data folder next to the exe.
To update: choose Exit from the tray icon and extract the new version over the old one.
To remove: turn off Start with Windows, set apps you routed to a silent output back to Default,
choose Exit from the tray icon and delete the folder.

Music of the demo: New Sunrise by nene (CC0, see demo\MUSIC.txt).
Guide and source code: https://github.com/brucegrapes/betteraudioforwindows
"@ | Set-Content -Encoding utf8 "$stage\README.txt"
Compress-Archive -Path $stage -DestinationPath $zip
$hash = (Get-FileHash -Algorithm SHA256 $zip).Hash.ToLower()
[IO.File]::WriteAllText("$zip.sha256", "$hash  $name.zip`n")   # LF only, so sha256sum -c accepts it
Write-Output "Packed $zip"
Write-Output "SHA-256 $hash"
