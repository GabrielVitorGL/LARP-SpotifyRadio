import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';

export function runAudioCheck(packageRoot, mods, option) {
    return spawnSync(path.join(packageRoot, 'audio-check.exe'), [option, path.join(mods, 'SpotifyRadio.ini')], {
        windowsHide: true, encoding: 'utf8', timeout: 20000, maxBuffer: 64 * 1024,
    });
}

function tail(file) {
    let descriptor;
    try {
        descriptor = fs.openSync(file, 'r');
        const size = fs.fstatSync(descriptor).size;
        const buffer = Buffer.alloc(Math.min(size, 96 * 1024));
        const read = fs.readSync(descriptor, buffer, 0, buffer.length, size - buffer.length);
        return buffer.subarray(0, read).toString('utf8');
    } catch {
        return '';
    } finally {
        if (descriptor !== undefined) fs.closeSync(descriptor);
    }
}

export function diagnosticReport({snapshot, spatial, metadata, viceHook, loader, installed, viceHookPresent}) {
    const matches = (text, pattern) => [...text.matchAll(pattern)].length;
    const route = /^Route spotify=([01]) devices=([0-9]{1,4}) alternatives=([0-9]{1,4}) spotifyOnSink=([01]) otherSpotify=([01])$/m.exec(snapshot);
    const check = /^AudioCheck status=([0-9]{1,3}) hr=([0-9a-f]{8}) played=([0-9]{1,16})$/mi.exec(snapshot);
    const playback = [...spatial.matchAll(/^Spotify WASAPI -> XAudio2: hr=([0-9a-f]{8}) capture=([0-9]{1,12}) output=([0-9]{1,12})(?= |\r?$)/gmi)].at(-1);
    const loaderErrors = [...loader.matchAll(/SpotifyRadioTrial[^\r\n]{0,100}(?:Windows error|code[=: ]+)\s*([0-9]{1,5})(?![0-9])/gi)]
        .slice(-12).map(result => Number(result[1]));
    return {
        format: 'spotify-radio-setup-diagnostics/1',
        setup: '1.1.3-experimental',
        managedInstallation: installed,
        viceHookPresent,
        audio: {
            scanStatus: check ? Number(check[1]) : null,
            scanHresult: check ? check[2] : null,
            spotifyRunning: route ? route[1] === '1' : null,
            outputDevices: route ? Number(route[2]) : null,
            alternativeDevices: route ? Number(route[3]) : null,
            spotifyOnConfirmedOutput: route ? route[4] === '1' : null,
            spotifyOnOtherOutput: route ? route[5] === '1' : null,
            runtimeActive: spatial.includes('Spatial Spotify active: verified alternate source'),
            runtimeUnverifiedOutput: spatial.includes('no verified silent output'),
            runtimeWaitingForSpotify: spatial.includes('Waiting for an exclusive Spotify session'),
            routeAbortCount: matches(spatial, /\[diag\] route_abort /g),
            captureFailures: matches(spatial, /WASAPI GetBuffer failed/g),
            lastCaptureHresult: playback ? playback[1] : null,
            lastCapturedPackets: playback ? Number(playback[2]) : null,
            lastSubmittedPackets: playback ? Number(playback[3]) : null,
        },
        bridge: {
            connected: metadata.includes('Connected to LARP native radio station.'),
            layoutRejected: metadata.includes('Bridge rejected:') && metadata.includes('installation layout'),
            publishedChanges: matches(metadata, /GSMTC published seq=[0-9]+/g),
            nativeTitleAccepted: viceHook.includes('Native title accepted GSMTC text'),
            nativeArtistAccepted: viceHook.includes('Native artist accepted GSMTC text'),
            spotifyLoaderErrors: loaderErrors,
        },
    };
}

export function collectDiagnostics(packageRoot, larp, mods, journal) {
    const snapshot = runAudioCheck(packageRoot, mods, '--inventory');
    return diagnosticReport({
        snapshot: snapshot.stdout ?? '',
        spatial: tail(path.join(mods, 'SpotifySpatialAudio.log')),
        metadata: tail(path.join(mods, 'SpotifyRadioDesktop.log')),
        viceHook: tail(path.join(mods, 'ViceHook.log')),
        loader: tail(path.join(larp, 'logs', 'play.log')),
        installed: fs.existsSync(journal),
        viceHookPresent: fs.existsSync(path.join(mods, 'ViceHook.dll')),
    });
}
