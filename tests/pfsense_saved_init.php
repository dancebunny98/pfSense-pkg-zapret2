<?php
// Run the saved profile's Lua initialization without traffic interception.
if (PHP_SAPI !== 'cli') exit(2);
require_once('/etc/inc/globals.inc');
require_once('/etc/inc/config.inc');
require_once('/etc/inc/functions.inc');
require_once('/usr/local/pkg/zapret2/includes/zapret2.inc');
$command = zapret2_build_command();
$command = str_replace([' --daemon', ' --pidfile=' . escapeshellarg(ZAPRET2_PID_FILE)], '', $command);
$output = [];
$code = 0;
exec($command . ' --intercept=0 2>&1', $output, $code);
if ($code !== 0) {
    fwrite(STDERR, implode("\n", array_slice($output, -10)) . "\n");
    exit($code);
}
echo "Saved profile Lua initialization passed.\n";
