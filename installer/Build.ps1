param(
    [string]$Release = "$PSScriptRoot/../vendor/SpotifyRadio-v1.1.2-pre-release.zip",
    [string]$StableSource = "$PSScriptRoot/..",
    [string]$Node = (Get-Command node.exe).Source,
    [string]$TestTempRoot = [IO.Path]::GetTempPath()
)
$ErrorActionPreference = 'Stop'
if ((Get-FileHash -LiteralPath $Release).Hash -ne '324bdecf75f6913c09f0974da6044a2d3d7ceffc89298a1519f6ec889afa553b') {
    throw 'Base archive does not match the verified Spotify Radio v1.1.2 release.'
}
$record = (Get-Content -LiteralPath "$PSScriptRoot/third-party/Node-runtime.txt" -Raw).Trim() -split ' '
if ((Get-FileHash -LiteralPath $Node).Hash -ne $record[1]) { throw 'Node binary does not match the verified runtime.' }
$build = Join-Path $PSScriptRoot ('build-' + [Guid]::NewGuid().ToString('N'))
$payload = Join-Path $build 'payload'
$null = New-Item -ItemType Directory -Path "$payload/engine","$PSScriptRoot/dist" -Force
Expand-Archive -LiteralPath $Release -DestinationPath "$payload/engine"
Copy-Item -LiteralPath $Node -Destination "$payload/node.exe"
Copy-Item -LiteralPath "$PSScriptRoot/third-party/NODE-LICENSE.txt" -Destination "$payload/NODE-LICENSE.txt"
Copy-Item -LiteralPath "$PSScriptRoot/src/audio-setup.mjs" -Destination "$payload/engine/audio-setup.mjs"
$include = (Resolve-Path -LiteralPath "$StableSource/src/spatial-radio").Path
$build = (Resolve-Path -LiteralPath $build).Path
$check = [IO.Path]::Combine($build, 'payload', 'engine', 'audio-check.exe')
& "$PSScriptRoot/src/Build-AudioCheck.cmd" $include $build $check
if ($LASTEXITCODE -ne 0) { throw 'Could not compile the standalone audio check.' }
$engine = "$payload/engine/Install.mjs"
$text = [IO.File]::ReadAllText($engine).Replace("`r`n","`n")
function Replace-Exact([string]$old,[string]$new) {
    if (!$script:text.Contains($old)) { throw "Installer adapter no longer matches the release: $old" }
    $script:text = $script:text.Replace($old,$new)
}
Replace-Exact "import fs from 'node:fs';" ("import fs from 'node:fs';"+"`n"+"import { runAudioCheck, collectDiagnostics } from './audio-setup.mjs';")
Replace-Exact "['install', 'update', 'audio', 'uninstall']" "['install', 'update', 'audio', 'uninstall', 'status', 'verify-audio', 'scan-audio', 'diagnose']"
Replace-Exact "spawnSync('powershell.exe'," "spawnSync(path.join(process.env.SystemRoot, 'System32', 'WindowsPowerShell', 'v1.0', 'powershell.exe'),"
Replace-Exact "    requireStopped();`n    const {root: larp, mods, journal} = installationLayout(larpArg);" @'
    const {root: larp, mods, journal} = installationLayout(larpArg);
    if (action === 'status') {
        const installed = exists(journal);
        const game = installed ? JSON.parse(fs.readFileSync(journal, 'utf8')).game :
            (exists(path.join(larp, 'game-dir.txt')) ? fs.readFileSync(path.join(larp, 'game-dir.txt'), 'utf8').trim() : '');
        console.log(JSON.stringify({root: larp, mods, game, installed, viceHook: exists(path.join(mods, 'ViceHook.dll'))}));
        return;
    }
    if (action === 'diagnose') {
        console.log(JSON.stringify(collectDiagnostics(packageRoot, larp, mods, journal), null, 2));
        return;
    }
    if (action === 'scan-audio') {
        const probe = runAudioCheck(packageRoot, mods, '--inventory');
        if (probe.stdout) console.log(probe.stdout.trim());
        assert(probe.status === 0, probe.error?.message ?? 'Could not inspect Windows audio.');
        return;
    }
    requireStopped();
    console.log('@stage:checks');
'@
Replace-Exact "    if (action === 'audio') {" "    if (action === 'audio' || action === 'verify-audio') {"
Replace-Exact @'
        const result = spawnSync(helper, ['--confirm-silent-route'], {windowsHide: true});
        const log = path.join(mods, 'SpotifySpatialAudio.log');
        if (exists(log)) console.log(fs.readFileSync(log, 'utf8').trim());
        assert(result.status === 0, result.error?.message ?? 'Could not confirm the Spotify output. See README.txt.');
'@ @'
        console.log('@stage:audio');
        const result = runAudioCheck(packageRoot, mods, action === 'verify-audio' ? '--preview' : '--confirm');
        if (result.stdout) console.log(result.stdout.trim());
        assert(result.status === 0, result.error?.message ?? 'The Spotify audio check did not pass.');
'@
Replace-Exact "        prepareName(targets[0].gameFile," "        console.log('@stage:resources');`n        prepareName(targets[0].gameFile,"
Replace-Exact "    const staging = fs.mkdtempSync(" "    console.log('@stage:files');`n    const staging = fs.mkdtempSync("
Replace-Exact "        const held = fs.mkdtempSync(" "        console.log('@stage:restore');`n        const held = fs.mkdtempSync("
[IO.File]::WriteAllText($engine,$text)
$zip = "$build/payload.zip"
Compress-Archive -Path "$payload/*" -DestinationPath $zip
$csc = "$env:WINDIR/Microsoft.NET/Framework64/v4.0.30319/csc.exe"
$exe = [IO.Path]::Combine($PSScriptRoot, 'dist', 'SpotifyRadioSetup-experimental.exe')
$zip = (Resolve-Path -LiteralPath $zip).Path
$source = (Resolve-Path -LiteralPath "$PSScriptRoot/src/Setup.cs").Path
$manifest = (Resolve-Path -LiteralPath "$PSScriptRoot/src/Setup.manifest").Path
& $csc /nologo /warnaserror /optimize+ /target:winexe /platform:x64 /codepage:65001 "/out:$exe" "/win32manifest:$manifest" "/resource:$zip,SpotifyRadio.Payload" /r:System.Windows.Forms.dll /r:System.Drawing.dll /r:System.IO.Compression.dll /r:System.IO.Compression.FileSystem.dll /r:System.Web.Extensions.dll $source
if ($LASTEXITCODE -ne 0) { throw 'Could not compile the GUI.' }
$temp = Join-Path $TestTempRoot ('sr-' + [Guid]::NewGuid().ToString('N').Substring(0,12))
$null = New-Item -ItemType Directory -Path $temp
$originalTemp = $env:TEMP
$originalTmp = $env:TMP
try {
    $env:TEMP = $env:TMP = $temp
    $testError = Join-Path $build 'self-test.error'
    $test = Start-Process -FilePath $exe -ArgumentList '--self-test' -WindowStyle Hidden -Wait -PassThru -RedirectStandardError $testError
    if ($test.ExitCode -ne 0) { throw "Installer self-test failed: $($test.ExitCode) $(Get-Content -LiteralPath $testError -Raw)" }
} finally {
    $env:TEMP = $originalTemp
    $env:TMP = $originalTmp
    [IO.Directory]::Delete($temp, $false)
}
Get-FileHash -LiteralPath $exe
