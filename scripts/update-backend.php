<?php
/* Update the FreeBSD zapret2 engine from its latest GitHub release. */
if (PHP_SAPI !== 'cli' || posix_geteuid() !== 0) {
    fwrite(STDERR, "Run as root from the pfSense shell or web action.\n");
    exit(2);
}
require_once('/etc/inc/globals.inc');
require_once('/etc/inc/config.inc');
require_once('/etc/inc/functions.inc');
require_once('/usr/local/pkg/zapret2/includes/zapret2.inc');

function backend_run(array $parts): string
{
    $command = implode(' ', array_map('escapeshellarg', $parts));
    $output = [];
    $code = 0;
    exec($command . ' 2>&1', $output, $code);
    if ($code !== 0) throw new RuntimeException($parts[0] . ' failed: ' . implode("\n", array_slice($output, -8)));
    return implode("\n", $output);
}

function backend_download(string $url, string $target): void
{
    if (!str_starts_with($url, 'https://github.com/bol-van/zapret2/releases/download/') &&
        $url !== 'https://api.github.com/repos/bol-van/zapret2/releases/latest') {
        throw new RuntimeException('Unexpected release URL');
    }
    backend_run(['curl', '-fLsS', '--connect-timeout', '15', '--max-time', '180',
        '-H', 'User-Agent: pfSense-pkg-zapret2', $url, '-o', $target]);
    if (!is_file($target) || filesize($target) === 0) throw new RuntimeException('Empty release download');
}

function backend_verify(string $sumFile, string $relative, string $file): void
{
    $sums = file($sumFile, FILE_IGNORE_NEW_LINES | FILE_SKIP_EMPTY_LINES);
    foreach ($sums as $line) {
        if (preg_match('/^([a-f0-9]{64})\s+\*?(.+)$/i', $line, $m) && $m[2] === $relative) {
            if (!hash_equals(strtolower($m[1]), hash_file('sha256', $file))) {
                throw new RuntimeException('Checksum mismatch: ' . $relative);
            }
            return;
        }
    }
    throw new RuntimeException('No release checksum for ' . $relative);
}

$temp = sys_get_temp_dir() . '/zapret2-backend-' . bin2hex(random_bytes(6));
if (!mkdir($temp, 0700)) exit(1);
$targets = [
    'binaries/freebsd-x86_64/dvtws2' => '/usr/local/bin/dvtws2',
    'lua/zapret-lib.lua' => '/usr/local/etc/zapret2/zapret-lib.lua',
    'lua/zapret-antidpi.lua' => '/usr/local/etc/zapret2/zapret-antidpi.lua',
];
$replaced = false;
$wasRunning = false;
$originalCfg = zapret2_get_config();
$exitCode = 0;
$checkOnly = in_array('--check', $argv, true);
try {
    backend_download('https://api.github.com/repos/bol-van/zapret2/releases/latest', $temp . '/release.json');
    $release = json_decode(file_get_contents($temp . '/release.json'), true, 512, JSON_THROW_ON_ERROR);
    $tag = $release['tag_name'] ?? '';
    if (!preg_match('/^v[0-9]+\.[0-9]+\.[0-9]+(?:\.[0-9]+)?$/', $tag)) throw new RuntimeException('Invalid release tag');
    $versionText = backend_run(['/usr/local/bin/dvtws2', '--version']);
    if (preg_match('/github version\s+' . preg_quote($tag, '/') . '\b/', $versionText)) {
        echo "zapret2 $tag is already installed.\n";
        return;
    }
    $assets = [];
    foreach ($release['assets'] ?? [] as $asset) $assets[$asset['name']] = $asset;
    $archiveName = 'zapret2-' . $tag . '.tar.gz';
    foreach ([$archiveName, 'sha256sum.txt'] as $name) {
        if (!isset($assets[$name])) throw new RuntimeException('Release asset missing: ' . $name);
    }
    foreach ([$archiveName => $temp . '/release.tar.gz', 'sha256sum.txt' => $temp . '/sha256sum.txt'] as $name => $destination) {
        backend_download($assets[$name]['browser_download_url'], $destination);
        $digest = $assets[$name]['digest'] ?? '';
        if (!preg_match('/^sha256:([a-f0-9]{64})$/i', $digest, $m) ||
            !hash_equals(strtolower($m[1]), hash_file('sha256', $destination))) {
            throw new RuntimeException('Release asset checksum mismatch: ' . $name);
        }
    }
    backend_run(['tar', '-xzf', $temp . '/release.tar.gz', '-C', $temp]);
    $root = $temp . '/zapret2-' . $tag;
    foreach ($targets as $relative => $target) {
        $source = $root . '/' . $relative;
        if (!is_file($source)) throw new RuntimeException('Release file missing: ' . $relative);
        if ($relative === 'binaries/freebsd-x86_64/dvtws2') {
            backend_verify($temp . '/sha256sum.txt', 'zapret2-' . $tag . '/' . $relative, $source);
        }
    }
    chmod($root . '/binaries/freebsd-x86_64/dvtws2', 0555);
    $candidateVersion = backend_run([$root . '/binaries/freebsd-x86_64/dvtws2', '--version']);
    if (strpos($candidateVersion, $tag) === false) throw new RuntimeException('Candidate binary version mismatch');
    if ($checkOnly) {
        echo "Validated zapret2 $tag release and checksums; installed version unchanged.\n";
        return;
    }

    $wasRunning = zapret2_is_running();
    if ($wasRunning && !zapret2_stop()) throw new RuntimeException('Could not stop Zapret2');
    foreach ($targets as $relative => $target) {
        if (!copy($target, $temp . '/old-' . basename($target))) throw new RuntimeException('Backup failed: ' . $target);
    }
    $replaced = true;
    foreach ($targets as $relative => $target) {
        if (!copy($root . '/' . $relative, $target)) throw new RuntimeException('Install failed: ' . $target);
        chmod($target, $relative === 'binaries/freebsd-x86_64/dvtws2' ? 0555 : 0644);
    }
    $cfg = zapret2_get_config();
    $checks = [zapret2_build_command()];
    $saved = $cfg;
    foreach (array_keys(zapret2_flowseal_profiles()) as $name) {
        $cfg['profile'] = 'flowseal:' . $name;
        $cfg['game_filter'] = 'all';
        $cfg['ipset_filter'] = 'loaded';
        $cfg['youtube_ws'] = 'ws-disorder';
        $config['installedpackages']['zapret2']['config'][0] = $cfg;
        $checks[] = zapret2_build_command();
    }
    $config['installedpackages']['zapret2']['config'][0] = $saved;
    foreach ($checks as $command) {
        backend_run(['/bin/sh', '-c', $command . ' --dry-run']);
        $initCommand = str_replace([' --daemon', ' --pidfile=' . escapeshellarg(ZAPRET2_PID_FILE)], '', $command);
        backend_run(['/bin/sh', '-c', $initCommand . ' --intercept=0']);
    }
    if ($wasRunning && !zapret2_start()) throw new RuntimeException('Updated engine failed to restart');
    $replaced = false;
    echo "Updated zapret2 to $tag; validated " . count($checks) . " configurations.\n";
} catch (Throwable $error) {
    $config['installedpackages']['zapret2']['config'][0] = $originalCfg;
    if ($replaced) {
        foreach ($targets as $relative => $target) {
            $backup = $temp . '/old-' . basename($target);
            if (is_file($backup)) copy($backup, $target);
        }
    }
    if ($wasRunning && !zapret2_is_running()) zapret2_start();
    fwrite(STDERR, $error->getMessage() . "\n");
    $exitCode = 1;
} finally {
    backend_run(['/bin/rm', '-rf', $temp]);
}
exit($exitCode);
