<?php
/* Compile Flowseal BAT strategies as data. Never execute BAT code. */
if (PHP_SAPI !== 'cli' || $argc !== 3) {
    fwrite(STDERR, "Usage: php convert.php SOURCE_DIRECTORY OUTPUT_JSON\n");
    exit(2);
}

$source = realpath($argv[1]);
if ($source === false || !is_dir($source . '/lists') || !is_dir($source . '/lua')) {
    fwrite(STDERR, "Invalid Flowseal source tree\n");
    exit(1);
}
$files = glob($source . '/general*.bat');
sort($files, SORT_STRING);
$profiles = [];
$allowed = ['blob', 'lua-init', 'template', 'new', 'name', 'import', 'filter-tcp',
    'filter-udp', 'filter-l7', 'hostlist', 'hostlist-domains', 'hostlist-exclude',
    'hostlist-exclude-domains', 'ipset', 'ipset-exclude', 'payload', 'out-range',
    'in-range', 'lua-desync', 'ipcache-hostname', 'ipcache-lifetime'];

foreach ($files as $file) {
    $body = file_get_contents($file);
    if ($body === false || !preg_match('/winws2\.exe\b/i', $body)) {
        continue;
    }
    $start = strpos($body, '--wf-tcp-out=');
    if ($start === false) {
        throw new RuntimeException('Missing WinDivert filter in ' . basename($file));
    }
    $body = substr($body, $start);
    preg_match_all('/--([a-z0-9-]+)(?:=(?:"[^"]*"|[^\s\^]+))?/i', $body, $matches, PREG_SET_ORDER);
    $args = [];
    $tcp = '';
    $udp = '';
    $youtubeMarker = false;
    foreach ($matches as $match) {
        $arg = $match[0];
        $key = strtolower($match[1]);
        if ($key === 'wf-tcp-out') { $tcp = substr($arg, strlen('--wf-tcp-out=')); continue; }
        if ($key === 'wf-udp-out') { $udp = substr($arg, strlen('--wf-udp-out=')); continue; }
        if (!in_array($key, $allowed, true)) {
            throw new RuntimeException('Unsupported BAT argument ' . $arg . ' in ' . basename($file));
        }
        $args[] = $arg;
    }
    // The BAT inserts this complete profile between the templates and Domain Quic.
    $youtubeMarker = strpos($body, '%YoutubeWSProfile%') !== false;
    if (!$youtubeMarker || $tcp === '' || $udp === '' || count($args) < 20) {
        throw new RuntimeException('Incomplete BAT strategy: ' . basename($file));
    }
    $name = pathinfo($file, PATHINFO_FILENAME);
    $profiles[$name] = ['tcp' => $tcp, 'udp' => $udp, 'args' => $args];
}
if (count($profiles) < 2 || !isset($profiles['general'])) {
    throw new RuntimeException('No complete Flowseal BAT strategies found');
}
$json = json_encode(['source' => 'Flowseal/zapret-discord-youtube', 'profiles' => $profiles], JSON_PRETTY_PRINT | JSON_UNESCAPED_SLASHES);
if ($json === false || file_put_contents($argv[2], $json . "\n") === false) {
    throw new RuntimeException('Could not write profiles');
}
echo 'Converted ' . count($profiles) . " BAT strategies\n";
