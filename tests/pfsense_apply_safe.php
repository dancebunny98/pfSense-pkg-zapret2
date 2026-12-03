<?php
// Recover from Flowseal settings that divert and rewrite nearly all WAN traffic.
if (PHP_SAPI !== 'cli') exit(2);
require_once('/etc/inc/globals.inc');
require_once('/etc/inc/config.inc');
require_once('/etc/inc/functions.inc');
require_once('/usr/local/pkg/zapret2/includes/zapret2.inc');
$original = zapret2_get_config();
if (!str_starts_with($original['profile'] ?? '', 'flowseal:')) {
    throw new RuntimeException('Saved profile is not a Flowseal preset');
}
$safe = $original;
$safe['game_filter'] = 'disabled';
$safe['ipset_filter'] = 'loaded';
$safe['youtube_ws'] = 'disabled';
zapret2_save_config($safe);
try {
    if (($safe['enabled'] ?? '') === 'on' && !zapret2_start()) {
        throw new RuntimeException('Could not start Flowseal with safe settings');
    }
} catch (Throwable $error) {
    zapret2_stop();
    zapret2_save_config($original);
    throw $error;
}
echo "Applied safe Flowseal filters and started the service.\n";
