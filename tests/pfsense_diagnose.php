<?php
if (PHP_SAPI !== 'cli') exit(2);
require_once('/etc/inc/globals.inc');
require_once('/etc/inc/config.inc');
require_once('/etc/inc/functions.inc');
require_once('/usr/local/pkg/zapret2/includes/zapret2.inc');
$cfg = zapret2_get_config();
$keys = ['enabled', 'profile', 'divert_port', 'game_filter', 'game_tcp_ports',
    'game_udp_ports', 'ipset_filter', 'youtube_ws', 'discord_fake', 'game_fake'];
$selected = array_intersect_key($cfg, array_flip($keys));
echo json_encode(['settings' => $selected, 'wan_devices' => zapret2_wan_devices(),
    'running' => zapret2_is_running()], JSON_PRETTY_PRINT | JSON_UNESCAPED_SLASHES), "\n";
