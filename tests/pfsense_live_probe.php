<?php
// Temporary, read-only config override for a WAN connectivity probe.
// Starts dvtws2 briefly, then restores the previous stopped state.
if (PHP_SAPI !== 'cli') exit(2);
require_once('/etc/inc/globals.inc');
require_once('/etc/inc/config.inc');
require_once('/etc/inc/functions.inc');
require_once($argv[1] ?? '/usr/local/pkg/zapret2/includes/zapret2.inc');
if (zapret2_is_running()) throw new RuntimeException('Refusing to probe while Zapret2 is running');
global $config;
$original = zapret2_get_config();
$probe = $original;
$probe['profile'] = 'flowseal:general';
$probe['game_filter'] = 'disabled';
$probe['ipset_filter'] = 'loaded';
$probe['youtube_ws'] = 'disabled';
$probe['alias_name'] = '';

function probe_site(string $url): string
{
    $output = [];
    $code = 0;
    $command = 'curl -k -sS -L -o /dev/null --connect-timeout 3 --max-time 8 -w ' .
        escapeshellarg('%{http_code}') . ' ' . escapeshellarg($url);
    exec($command . ' 2>&1', $output, $code);
    return 'exit=' . $code . ' result=' . implode(' ', $output);
}

foreach (['https://example.com', 'https://www.youtube.com'] as $url) {
    echo 'before ' . $url . ': ' . probe_site($url) . "\n";
}
try {
    $config['installedpackages']['zapret2']['config'][0] = $probe;
    if (!zapret2_start()) throw new RuntimeException('dvtws2 did not start');
    echo "dvtws2 started with safe Flowseal settings\n";
    foreach (['https://example.com', 'https://www.youtube.com'] as $url) {
        echo 'during ' . $url . ': ' . probe_site($url) . "\n";
    }
    $rules = [];
    exec("ipfw -a list | grep -E '^12[0-9]{3}'", $rules);
    echo 'rules: ' . implode("\n", $rules) . "\n";
} finally {
    zapret2_stop();
    $config['installedpackages']['zapret2']['config'][0] = $original;
    echo "Probe stopped; saved settings restored in memory.\n";
}
