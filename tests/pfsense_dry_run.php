<?php
// Validate converted Flowseal commands against the installed FreeBSD dvtws2.
// Usage: php pfsense_dry_run.php FLOWSEAL_TREE ZAPRET2_INCLUDE [--init]
if (PHP_SAPI !== 'cli' || $argc < 3) exit(2);
define('ZAPRET2_FLOWSEAL_DIR', realpath($argv[1]));
require $argv[2];
global $config;
$profiles = zapret2_flowseal_profiles();
if (count($profiles) < 2) throw new RuntimeException('No compiled profiles');
$failures = [];
foreach (array_keys($profiles) as $name) {
    $config['installedpackages']['zapret2']['config'][0] = [
        'profile' => 'flowseal:' . $name,
        'divert_port' => 990,
        'game_filter' => 'all',
        'game_tcp_ports' => '1024-65535',
        'game_udp_ports' => '1024-65535',
        'ipset_filter' => 'loaded',
        'youtube_ws' => 'ws-disorder',
    ];
    $output = [];
    $code = 0;
    $command = zapret2_build_command();
    exec($command . ' --dry-run 2>&1', $output, $code);
    if ($code !== 0) {
        $failures[$name] = implode("\n", array_slice($output, -8));
        continue;
    }
    if (in_array('--init', $argv, true)) {
        $command = str_replace([' --daemon', ' --pidfile=' . escapeshellarg(ZAPRET2_PID_FILE)], '', $command);
        $output = [];
        exec($command . ' --intercept=0 2>&1', $output, $code);
        if ($code !== 0) $failures[$name] = implode("\n", array_slice($output, -8));
    }
}
if ($failures) {
    foreach ($failures as $name => $error) fwrite(STDERR, "$name: $error\n");
    exit(1);
}
echo 'dvtws2 validation passed for ' . count($profiles) . " Flowseal strategies\n";
