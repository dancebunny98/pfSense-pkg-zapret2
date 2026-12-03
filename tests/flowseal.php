<?php
// Run: php tests/flowseal.php ../zapret-discord-youtube-main
if (PHP_SAPI !== 'cli' || !isset($argv[1])) exit(2);
$tmp = sys_get_temp_dir() . '/zapret2-conversion-' . bin2hex(random_bytes(4));
mkdir($tmp);
$convert = dirname(__DIR__) . '/scripts/convert.php';
$command = escapeshellarg(PHP_BINARY) . ' ' . escapeshellarg($convert) . ' '
    . escapeshellarg($argv[1]) . ' ' . escapeshellarg($tmp . '/profiles.json');
exec($command, $output, $code);
if ($code !== 0) throw new RuntimeException('Conversion failed: ' . implode(' ', $output));
define('ZAPRET2_FLOWSEAL_DIR', $tmp);
require dirname(__DIR__) . '/files/usr/local/pkg/zapret2/includes/zapret2.inc';
$profiles = zapret2_flowseal_profiles();
if (count($profiles) < 24) throw new RuntimeException('Missing BAT strategies');
foreach ($profiles as $name => $profile) {
    foreach (['disabled', 'tcp', 'udp', 'all'] as $game) {
        $cfg = ['game_filter' => $game, 'game_tcp_ports' => '1024-65535',
            'game_udp_ports' => '1024-65535', 'ipset_filter' => 'loaded',
            'youtube_ws' => 'ws-disorder'];
        foreach (['tcp', 'udp'] as $protocol) {
            if (!zapret2_valid_ports(zapret2_flowseal_ports($profile, $cfg, $protocol))) {
                throw new RuntimeException("Invalid $protocol ports: $name");
            }
        }
        $args = zapret2_flowseal_args($name, $cfg);
        if (count($args) < 20 || strpos(implode(' ', $args), '%') !== false) {
            throw new RuntimeException('Unconverted BAT variable or missing arguments: ' . $name);
        }
        if (!in_array('--name=GooglevideoWS', $args, true)) throw new RuntimeException('Missing YouTube WS');
    }
    foreach (['disabled', 'ws-fake', 'ws-disorder2'] as $ws) {
        $args = zapret2_flowseal_args($name, ['game_filter' => 'all', 'ipset_filter' => 'loaded', 'youtube_ws' => $ws]);
        if (in_array('--name=GooglevideoWS', $args, true) !== ($ws !== 'disabled')) {
            throw new RuntimeException('Wrong YouTube WS mode in ' . $name);
        }
    }
}
$alt = zapret2_flowseal_args('general (ALT13)', ['game_filter' => 'all', 'ipset_filter' => 'loaded', 'youtube_ws' => 'disabled']);
if (!preg_grep('/quic-upgrade\.lua/', $alt)) throw new RuntimeException('Extra Lua init lost');
$none = zapret2_flowseal_args('general', ['game_filter' => 'disabled', 'ipset_filter' => 'none', 'youtube_ws' => 'disabled']);
if (preg_grep('/^--ipset=/', $none)) throw new RuntimeException('IPSet none failed');
$any = zapret2_flowseal_args('general', ['game_filter' => 'all', 'ipset_filter' => 'any', 'youtube_ws' => 'disabled']);
if (preg_grep('/^--ipset=/', $any)) throw new RuntimeException('IPSet any failed');
unlink($tmp . '/profiles.json');
rmdir($tmp);
echo 'Converted and checked ' . count($profiles) . " BAT strategies\n";
