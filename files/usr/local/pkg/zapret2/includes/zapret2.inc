<?php
/*
 * zapret2.inc — pfSense package helper for Zapret2 DPI bypass
 *
 * This file is included by:
 *  - zapret2.php (GUI page)
 *  - zapret2 rc.d script (via PHP CLI)
 *  - package XML hooks (install/deinstall/resync)
 */

if (!defined('ZAPRET2_INCLUDED')) {
    define('ZAPRET2_INCLUDED', true);
}

define('ZAPRET2_DVTWS_BIN',    '/usr/local/bin/dvtws2');
define('ZAPRET2_LUA_DIR',      '/usr/local/etc/zapret2');
define('ZAPRET2_CONF_DIR',     '/usr/local/etc/zapret2');
define('ZAPRET2_PROFILES_CONF','/usr/local/etc/zapret2/profiles.conf');
define('ZAPRET2_LOG_FILE',     '/var/log/zapret2.log');
define('ZAPRET2_PID_FILE',     '/var/run/zapret2.pid');
define('ZAPRET2_DIVERT_PORT',    990);
define('ZAPRET2_TAG',            'pfSense-pkg-zapret2');
define('ZAPRET2_DISCORD_HOSTLIST', '/usr/local/etc/zapret2/discord-hostlist.txt');
define('ZAPRET2_YOUTUBE_HOSTLIST', '/usr/local/etc/zapret2/youtube-hostlist.txt');
define('ZAPRET2_PRESET_DIR', '/usr/local/etc/zapret2/preset-any');
if (!defined('ZAPRET2_FLOWSEAL_DIR')) {
    define('ZAPRET2_FLOWSEAL_DIR', '/usr/local/etc/zapret2/flowseal');
}

function zapret2_flowseal_profiles(): array
{
    $data = json_decode(@file_get_contents(ZAPRET2_FLOWSEAL_DIR . '/profiles.json') ?: '', true);
    return is_array($data['profiles'] ?? null) ? $data['profiles'] : [];
}

function zapret2_flowseal_fakes(): array
{
    $files = glob(ZAPRET2_FLOWSEAL_DIR . '/bin/*.bin') ?: [];
    $names = [];
    foreach ($files as $file) {
        $name = basename($file);
        if (strpos($name, 'ACTIVE_') !== 0) $names[$name] = $name;
    }
    return $names;
}

function zapret2_apply_fakes(array $cfg): void
{
    $available = zapret2_flowseal_fakes();
    foreach (['discord_fake' => 'ACTIVE_DISCORD_UDP.bin', 'game_fake' => 'ACTIVE_GAME_UDP.bin'] as $key => $target) {
        $name = $cfg[$key] ?? '';
        if ($name !== '' && isset($available[$name])) {
            if (!copy(ZAPRET2_FLOWSEAL_DIR . '/bin/' . $name, ZAPRET2_FLOWSEAL_DIR . '/bin/' . $target)) {
                throw new RuntimeException('Cannot replace active fake: ' . $target);
            }
        }
    }
}

function zapret2_valid_ports(string $value): bool
{
    foreach (explode(',', $value) as $item) {
        if (!preg_match('/^([1-9][0-9]{0,4})(?:-([1-9][0-9]{0,4}))?$/', $item, $m)) return false;
        if ((int)$m[1] > 65535 || (isset($m[2]) && ((int)$m[2] > 65535 || (int)$m[2] < (int)$m[1]))) return false;
    }
    return true;
}

function zapret2_flowseal_ports(array $profile, array $cfg, string $protocol): string
{
    $game = $cfg['game_filter'] ?? 'disabled';
    $default = $protocol === 'tcp' ? '1024-65535' : '1024-65535';
    $range = (string)($cfg['game_' . $protocol . '_ports'] ?? $default);
    if (!zapret2_valid_ports($range)) $range = $default;
    $active = $game === 'all' || $game === $protocol;
    $raw = str_replace('%GameFilter' . strtoupper($protocol) . '%', $active ? $range : '', $profile[$protocol]);
    $raw = trim($raw, ',');
    if (!zapret2_valid_ports($raw)) throw new RuntimeException('Invalid converted port list');
    return $raw;
}

function zapret2_flowseal_ws_args(string $mode): array
{
    if ($mode === 'disabled') return [];
    $modes = [
        'ws-fake' => ['--blob=gz:0x00000000', '--lua-desync=fake:blob=gz:tcp_seq=-10000:tcp_ack=-66000:ip_id=zero:repeats=5', '--lua-desync=multidisorder:pos=1,midsld:ip_id=zero'],
        'ws-disorder' => ['--lua-desync=multidisorder:pos=1,midsld-1:ip_id=zero'],
        'ws-disorder2' => ['--lua-desync=multidisorder:pos=1,sld+2,midsld+2,endhost-3:ip_id=zero'],
    ];
    if (!isset($modes[$mode])) throw new RuntimeException('Invalid YouTube WS mode');
    $actions = $modes[$mode];
    return array_merge([
        '--name=GooglevideoWS', '--filter-tcp=443', '--hostlist-domains=googlevideo.com',
        '--payload=all', '--in-range=-s1', '--lua-desync=wssize_first_retry',
        '--lua-desync=wssize_compensate', '--in-range=x', '--lua-desync=wssize:wsize=1:scale=1',
        '--payload=tls_client_hello',
    ], $actions, ['--new']);
}

function zapret2_flowseal_args(string $name, array $cfg): array
{
    $profiles = zapret2_flowseal_profiles();
    if (!isset($profiles[$name])) throw new RuntimeException('Flowseal strategy is unavailable: ' . $name);
    $raw = $profiles[$name]['args'];
    $result = [];
    $extraInit = [];
    $segment = [];
    $ipsetMode = $cfg['ipset_filter'] ?? 'loaded';
    $game = $cfg['game_filter'] ?? 'disabled';
    $ws = $cfg['youtube_ws'] ?? 'ws-disorder';
    $append = static function (array $segment) use (&$result, $ipsetMode, $game): void {
        $joined = implode(' ', $segment);
        if (strpos($joined, '--name=GameFilter ') !== false || strpos($joined, '--name=GameFilter_') !== false || strpos($joined, '--name="GameFilter ') !== false) {
            if ($game === 'disabled' || (strpos($joined, 'GameFilter TCP') !== false && !in_array($game, ['tcp', 'all'], true)) || (strpos($joined, 'GameFilter UDP') !== false && !in_array($game, ['udp', 'all'], true))) return;
        }
        if ($ipsetMode === 'none' && preg_grep('/^--ipset=/', $segment)) return;
        foreach ($segment as $arg) {
            if ($ipsetMode === 'any' && strncmp($arg, '--ipset=', 8) === 0) continue;
            $result[] = $arg;
        }
    };
    foreach ($raw as $arg) {
        if (strncmp($arg, '--lua-init=', 11) === 0) {
            if (strpos($arg, 'blobs.lua') === false && strpos($arg, 'zapret-lib.lua') === false && strpos($arg, 'zapret-antidpi.lua') === false) {
                $extraInit[] = str_replace(['%LUA%', '"', '\\'], [ZAPRET2_FLOWSEAL_DIR . '/lua/', '', '/'], $arg);
            }
            continue;
        }
        if ($arg === '--new') {
            $segment[] = $arg;
            $append($segment);
            $segment = [];
            continue;
        }
        $arg = str_replace(['%LISTS%', '%LUA%', '%GameFilterTCP%', '%GameFilterUDP%'],
            [ZAPRET2_FLOWSEAL_DIR . '/lists/', ZAPRET2_FLOWSEAL_DIR . '/lua/',
             $game === 'all' || $game === 'tcp' ? ($cfg['game_tcp_ports'] ?? '1024-65535') : '12',
             $game === 'all' || $game === 'udp' ? ($cfg['game_udp_ports'] ?? '1024-65535') : '12'], $arg);
        $arg = str_replace('\\', '/', $arg);
        $arg = str_replace('"', '', $arg);
        if (preg_match('/%[A-Za-z]+%/', $arg)) throw new RuntimeException('Unknown BAT variable: ' . $arg);
        $segment[] = $arg;
    }
    if ($segment) $append($segment);
    // Insert WS before the first real traffic profile, after inherited templates.
    $wsArgs = zapret2_flowseal_ws_args($ws);
    if ($wsArgs) {
        $at = array_search('--name=Domain Quic', $result, true);
        if ($at === false) throw new RuntimeException('Domain Quic profile missing');
        array_splice($result, $at, 0, $wsArgs);
    }
    return array_merge($extraInit, $result);
}

// ---------------------------------------------------------------------------
// Config read/write
// ---------------------------------------------------------------------------

function zapret2_get_config(): array
{
    global $config;
    return $config['installedpackages']['zapret2']['config'][0] ?? [];
}

function zapret2_save_config(array $cfg): void
{
    global $config;
    if (!is_array($config['installedpackages']['zapret2'] ?? null)) {
        $config['installedpackages']['zapret2'] = [];
    }
    if (!is_array($config['installedpackages']['zapret2']['config'] ?? null)) {
        $config['installedpackages']['zapret2']['config'] = [];
    }
    $config['installedpackages']['zapret2']['config'][0] = $cfg;
    write_config('Zapret2: save configuration');
}

// ---------------------------------------------------------------------------
// Input sanitization
// ---------------------------------------------------------------------------

function zapret2_sanitize_iface(string $raw): string
{
    // Interface names: letters, digits, underscores only
    return preg_replace('/[^a-zA-Z0-9_]/', '', $raw);
}

function zapret2_wan_devices(): array
{
    global $config;
    $devices = [];
    foreach (($config['interfaces'] ?? []) as $interface) {
        if (trim((string)($interface['gateway'] ?? '')) === '') continue;
        $device = zapret2_sanitize_iface((string)($interface['if'] ?? ''));
        if ($device !== '') $devices[$device] = $device;
    }
    return array_values($devices);
}

function zapret2_sanitize_domains(string $raw): array
{
    $lines   = preg_split('/[\r\n]+/', $raw);
    $domains = [];
    foreach ($lines as $line) {
        $domain = strtolower(trim($line));
        // Skip empty lines and comments
        if ($domain === '' || $domain[0] === '#') {
            continue;
        }
        // Basic domain validation: allow hostnames and wildcard prefix (*.example.com)
        $check = ltrim($domain, '*.');
        if (preg_match('/^[a-z0-9]([a-z0-9\-]*[a-z0-9])?(\.[a-z0-9]([a-z0-9\-]*[a-z0-9])?)*$/', $check)) {
            $domains[] = $domain;
        }
    }
    return $domains;
}

function zapret2_sanitize_args(string $raw): string
{
    // Strip null bytes and control characters; keep printable ASCII
    return preg_replace('/[^\x20-\x7E]/', '', trim($raw));
}

function zapret2_sanitize_port(int $port): int
{
    if ($port < 1 || $port > 65535) {
        return ZAPRET2_DIVERT_PORT;
    }
    return $port;
}

// ---------------------------------------------------------------------------
// Profile handling
// ---------------------------------------------------------------------------

/*
 * Built-in profile argument templates for dvtws2 Lua-based desync strategies.
 * These map to --lua-desync= arguments passed to dvtws2.
 * See also /usr/local/etc/zapret2/profiles.conf for documentation.
 */
function zapret2_get_profile_args(string $profile, array $cfg = []): array
{
    switch ($profile) {
        case 'safe':
            // Minimal impact: TCP stream splitting only
            return [
                '--lua-desync=multisplit',
            ];

        case 'default':
            // Balanced: multisplit + fake TLS with md5sig
            return [
                '--lua-desync=multisplit',
                '--lua-desync=fake:blob=fake_default_tls:tcp_md5',
            ];

        case 'multidisorder':
            // multidisorder with seqovl — effective on Rostelecom, Beeline, MTS
            return [
                '--lua-desync=multidisorder:pos=1,midsld:seqovl=1',
            ];

        case 'fake_disorder':
            // fake TLS + multidisorder — effective on some regional ISPs
            return [
                '--lua-desync=fake:blob=fake_default_tls:tcp_md5:repeats=11',
                '--lua-desync=multidisorder:pos=1,midsld',
            ];

        case 'wssize':
            // TCP window size reduction — works when fragment-based methods fail
            return [
                '--lua-desync=wssize:wsize=1:scale=6',
                '--lua-desync=multisplit:pos=midsld',
            ];

        case 'fake_aggressive':
            // Aggressive fake TLS with high repeat count + multidisorder — for stubborn DPI
            return [
                '--lua-desync=fake:blob=fake_default_tls:tcp_md5:repeats=15',
                '--lua-desync=multidisorder:pos=1,midsld',
            ];

        case 'syndata':
            // SYN packet with data — alternative when fragment-based methods are blocked
            return [
                '--lua-desync=syndata',
                '--lua-desync=multisplit:pos=host',
            ];

        case 'wssize_disorder':
            // Window size reduction combined with multidisorder — combo method
            return [
                '--lua-desync=wssize:wsize=1:scale=6',
                '--lua-desync=multidisorder:pos=1,midsld:seqovl=1',
            ];

        case 'tls_clone':
            // TLS Client Hello clone — mirrors the handshake to confuse stateful DPI
            return [
                '--lua-desync=tls_client_hello_clone',
                '--lua-desync=multisplit:pos=midsld',
            ];

        case 'custom':
            // User-supplied raw arguments — used verbatim (validated for printable chars only)
            $raw = zapret2_sanitize_args($cfg['custom_args'] ?? '');
            return $raw !== '' ? [$raw] : [];

        case 'preset_any':
        case 'preset_auto':
            $file = ZAPRET2_PRESET_DIR . '/' . ($profile === 'preset_auto' ? 'preset-auto.args' : 'preset.args');
            return is_readable($file) ? [preg_replace('/\s+/', ' ', trim(file_get_contents($file)))] : [];

        default:
            return [];
    }
}

// ---------------------------------------------------------------------------
// Discord hostlist writer
// ---------------------------------------------------------------------------

function zapret2_write_discord_hostlist(): void
{
    $domains = [
        'discord.com',
        '*.discord.com',
        'discordapp.com',
        '*.discordapp.com',
        'discord.gg',
        'discord.media',
        '*.discord.media',
        'discordapp.net',
        '*.discordapp.net',
        'discordcdn.com',
        '*.discordcdn.com',
        'discord.new',
        'discord.co',
    ];
    $result = file_put_contents(ZAPRET2_DISCORD_HOSTLIST, implode("\n", $domains) . "\n");
    if ($result === false) {
        zapret2_log('ERROR: failed to write discord hostlist to ' . ZAPRET2_DISCORD_HOSTLIST);
        return;
    }
    chmod(ZAPRET2_DISCORD_HOSTLIST, 0644);
}

// ---------------------------------------------------------------------------
// YouTube hostlist writer
// ---------------------------------------------------------------------------

function zapret2_write_youtube_hostlist(): void
{
    $domains = [
        'youtube.com',
        '*.youtube.com',
        'youtu.be',
        'youtube-nocookie.com',
        '*.youtube-nocookie.com',
        'youtube-ui.l.google.com',
        'wide-youtube.l.google.com',
        'youtubekids.com',
        '*.youtubekids.com',
        'youtubei.googleapis.com',
        'youtubeembeddedplayer.googleapis.com',
        'yt-video-upload.l.google.com',
        'googlevideo.com',
        '*.googlevideo.com',
        'yt3.ggpht.com',
        'yt4.ggpht.com',
        'yt3.googleusercontent.com',
        'ytimg.com',
        '*.ytimg.com',
        'ytimg.l.google.com',
        'jnn-pa.googleapis.com',
        'play.google.com',
    ];
    $result = file_put_contents(ZAPRET2_YOUTUBE_HOSTLIST, implode("\n", $domains) . "\n");
    if ($result === false) {
        zapret2_log('ERROR: failed to write youtube hostlist to ' . ZAPRET2_YOUTUBE_HOSTLIST);
        return;
    }
    chmod(ZAPRET2_YOUTUBE_HOSTLIST, 0644);
}

// ---------------------------------------------------------------------------
// Alias → ipfw table resolver
// ---------------------------------------------------------------------------

function zapret2_resolve_alias_to_table(): bool
{
    if (!function_exists('filter_expand_alias_array')) {
        require_once('/etc/inc/filter.inc');
    }

    $cfg       = zapret2_get_config();
    $aliasName = trim($cfg['alias_name'] ?? '');

    if ($aliasName === '') {
        return false;
    }

    mwexec('ipfw table 1 flush 2>/dev/null; true');

    $entries = filter_expand_alias_array($aliasName);

    if (empty($entries)) {
        zapret2_log('WARNING: alias "' . $aliasName . '" empty or not found — falling back to "any"');
        return false;
    }

    $added = 0;
    foreach ($entries as $entry) {
        $entry = trim($entry);
        if (!preg_match('/^[0-9]{1,3}(\.[0-9]{1,3}){3}(\/[0-9]+)?$/', $entry)
            && !preg_match('/^[0-9a-fA-F:]+\/[0-9]+$/', $entry)
            && !preg_match('/^[0-9a-fA-F:]+$/', $entry)) {
            zapret2_log('alias entry "' . $entry . '" is not IP/CIDR, skipping');
            continue;
        }
        if (mwexec('ipfw table 1 add ' . escapeshellarg($entry) . ' 2>/dev/null') === 0) {
            $added++;
        }
    }

    if ($added === 0) {
        zapret2_log('WARNING: alias "' . $aliasName . '" has no valid IP/CIDR entries — falling back to "any"');
        return false;
    }

    zapret2_log('alias "' . $aliasName . '": ' . $added . ' entries loaded into ipfw table 1');
    return true;
}

// ---------------------------------------------------------------------------
// Command builder
// ---------------------------------------------------------------------------

function zapret2_build_command(): string
{
    $cfg     = zapret2_get_config();
    $profile = $cfg['profile'] ?? 'default';
    if (strncmp($profile, 'flowseal:', 9) === 0) {
        $name = substr($profile, 9);
        $args = zapret2_flowseal_args($name, $cfg);
        $parts = [escapeshellarg(ZAPRET2_DVTWS_BIN), '--daemon',
            '--pidfile=' . escapeshellarg(ZAPRET2_PID_FILE),
            '--port=' . zapret2_sanitize_port((int)($cfg['divert_port'] ?? ZAPRET2_DIVERT_PORT)),
            '--chdir=' . escapeshellarg(ZAPRET2_FLOWSEAL_DIR),
            '--ipcache-hostname=1',
            '--lua-init=@' . escapeshellarg(ZAPRET2_FLOWSEAL_DIR . '/lua/blobs.lua'),
            '--lua-init=@' . escapeshellarg(ZAPRET2_FLOWSEAL_DIR . '/lua/zapret-lib.lua'),
            '--lua-init=@' . escapeshellarg(ZAPRET2_FLOWSEAL_DIR . '/lua/zapret-antidpi.lua')];
        if (($cfg['youtube_ws'] ?? 'ws-disorder') !== 'disabled') {
            $parts[] = '--lua-init=@' . escapeshellarg(ZAPRET2_FLOWSEAL_DIR . '/lua/wssize-compensate.lua');
            $parts[] = '--lua-init=@' . escapeshellarg(ZAPRET2_FLOWSEAL_DIR . '/lua/wssize-retry.lua');
        }
        foreach ($args as $arg) $parts[] = escapeshellarg($arg);
        if (($cfg['debug'] ?? '') === 'on') $parts[] = '--debug=1';
        return implode(' ', $parts);
    }
    $args    = zapret2_get_profile_args($profile, $cfg);

    $divertPort = zapret2_sanitize_port((int) ($cfg['divert_port'] ?? ZAPRET2_DIVERT_PORT));

    $parts = [escapeshellarg(ZAPRET2_DVTWS_BIN)];

    // Daemon mode
    $parts[] = '--daemon';
    $parts[] = '--pidfile=' . escapeshellarg(ZAPRET2_PID_FILE);

    // Divert socket port
    $parts[] = '--port=' . $divertPort;

    if (in_array($profile, ['preset_any', 'preset_auto'], true)) {
        $parts[] = '--lua-init=@' . escapeshellarg(ZAPRET2_PRESET_DIR . '/blobs.lua');
    }

    // Lua init files (required)
    $parts[] = '--lua-init=@' . escapeshellarg(ZAPRET2_LUA_DIR . '/zapret-lib.lua');
    $parts[] = '--lua-init=@' . escapeshellarg(ZAPRET2_LUA_DIR . '/zapret-antidpi.lua');
    if ($profile === 'preset_auto') {
        $parts[] = '--lua-init=@' . escapeshellarg(ZAPRET2_PRESET_DIR . '/zapret-auto.lua');
    }

    // Append profile Lua desync arguments
    foreach ($args as $arg) {
        $parts[] = $arg;
    }

    // Discord hostlist filter
    if ($profile !== 'preset_any' && ($cfg['discord_enabled'] ?? '') === 'on') {
        $parts[] = '--hostlist=' . escapeshellarg(ZAPRET2_DISCORD_HOSTLIST);
    }

    // YouTube hostlist filter
    if ($profile !== 'preset_any' && ($cfg['youtube_enabled'] ?? '') === 'on') {
        $parts[] = '--hostlist=' . escapeshellarg(ZAPRET2_YOUTUBE_HOSTLIST);
    }

    // Debug logging
    if (($cfg['debug'] ?? '') === 'on') {
        $parts[] = '--debug';
    }

    return implode(' ', $parts);
}

function zapret2_build_command_dry(): string
{
    return zapret2_build_command();
}

function zapret2_validate_preset(): bool
{
    global $config;
    $profile = zapret2_get_config()['profile'] ?? 'preset_any';
    if (!zapret2_wan_devices()) {
        zapret2_log('ERROR: preset requires an interface with a configured WAN gateway');
        return false;
    }
    $required = ['blobs.lua', 'bin/ACTIVE_DISCORD_UDP.bin', 'bin/ACTIVE_GAME_UDP.bin',
        'bin/quic_initial_www_google_com.bin', 'bin/stun2.bin',
        'bin/tls_clienthello_www_google_com.bin', 'bin/tls_clienthello_www_sferum_ru.bin',
        'lists/list-general.txt', 'lists/list-general-user.txt', 'lists/list-exclude.txt',
        'lists/list-exclude-user.txt', 'lists/list-google.txt', 'lists/ipset-exclude.txt',
        'lists/ipset-exclude-user.txt',
        $profile === 'preset_auto' ? 'preset-auto.args' : 'preset.args'];
    if ($profile === 'preset_auto') $required[] = 'zapret-auto.lua';
    foreach ($required as $relative) {
        if (!is_readable(ZAPRET2_PRESET_DIR . '/' . $relative)) {
            zapret2_log('ERROR: preset file missing: ' . $relative);
            return false;
        }
    }
    $ret = mwexec(zapret2_build_command() . ' --dry-run >> ' . escapeshellarg(ZAPRET2_LOG_FILE) . ' 2>&1');
    if ($ret !== 0) zapret2_log('ERROR: preset dvtws2 --dry-run failed');
    return $ret === 0;
}

// ---------------------------------------------------------------------------
// Firewall / kernel setup helpers
// ---------------------------------------------------------------------------

function zapret2_load_kernel_modules(): void
{
    mwexec('kldload ipfw 2>/dev/null; true');
    mwexec('kldload ipdivert 2>/dev/null; true');
}

function zapret2_set_ipfw_sysctls(): void
{
    mwexec('sysctl net.inet.ip.pfil.outbound=ipfw,pf 2>/dev/null; true');
    mwexec('sysctl net.inet.ip.pfil.inbound=ipfw,pf 2>/dev/null; true');
    mwexec('sysctl net.inet6.ip6.pfil.outbound=ipfw,pf 2>/dev/null; true');
    mwexec('sysctl net.inet6.ip6.pfil.inbound=ipfw,pf 2>/dev/null; true');
}

function zapret2_reset_ipfw_sysctls(): void
{
    mwexec('sysctl net.inet.ip.pfil.outbound=pf 2>/dev/null; true');
    mwexec('sysctl net.inet.ip.pfil.inbound=pf 2>/dev/null; true');
    mwexec('sysctl net.inet6.ip6.pfil.outbound=pf 2>/dev/null; true');
    mwexec('sysctl net.inet6.ip6.pfil.inbound=pf 2>/dev/null; true');
}

function zapret2_add_ipfw_rule(): void
{
    $cfg           = zapret2_get_config();
    $divertPort    = zapret2_sanitize_port((int) ($cfg['divert_port'] ?? ZAPRET2_DIVERT_PORT));
    // pfSense needs pf re-enabled after ipfw module loading.
    mwexec('pfctl -d 2>/dev/null; pfctl -e 2>/dev/null; true');
    $profileName = $cfg['profile'] ?? '';
    if (strncmp($profileName, 'flowseal:', 9) === 0) {
        $source = zapret2_flowseal_profiles()[substr($profileName, 9)] ?? null;
        if (!$source) throw new RuntimeException('Flowseal strategy is unavailable');
        $tcp = zapret2_flowseal_ports($source, $cfg, 'tcp');
        $udp = zapret2_flowseal_ports($source, $cfg, 'udp');
        $devices = zapret2_wan_devices();
        if (!$devices) throw new RuntimeException('No WAN interface with a configured gateway');
        zapret2_remove_ipfw_rule();
        $aliasName = trim($cfg['alias_name'] ?? '');
        if ($aliasName !== '' && !zapret2_resolve_alias_to_table()) {
            throw new RuntimeException('Selected alias has no usable IP addresses: ' . $aliasName);
        }
        $destination = $aliasName === '' ? 'any' : escapeshellarg('table(1)');
        // Both directions are required for the YouTube window size retry profile.
        $number = 12000;
        $add = static function (string $rule) use (&$number, $divertPort): void {
            file_put_contents('/var/run/zapret2.ipfw-rules', $number . "\n", FILE_APPEND);
            if (mwexec('ipfw add ' . $number . ' divert ' . $divertPort . ' ' . $rule) !== 0) {
                zapret2_remove_ipfw_rule();
                throw new RuntimeException('IPFW rejected divert rule ' . $number);
            }
            $number++;
        };
        foreach ($devices as $device) {
            foreach (explode(',', $tcp) as $port) {
                $add('tcp from any to ' . $destination . ' ' . $port . ' out via ' . $device . ' not diverted not sockarg');
                if (($cfg['youtube_ws'] ?? 'ws-disorder') !== 'disabled' && $port === '443') {
                    $add('tcp from ' . $destination . ' 443 to any in recv ' . $device . ' not diverted not sockarg');
                }
            }
            foreach (explode(',', $udp) as $port) {
                $add('udp from any to ' . $destination . ' ' . $port . ' out via ' . $device . ' not diverted not sockarg');
            }
        }
        return;
    }
    $aliasName     = trim($cfg['alias_name'] ?? '');
    $discordOn     = ($cfg['discord_enabled'] ?? '') === 'on';
    $discordUdpOn  = ($cfg['discord_udp_enabled'] ?? '') === 'on';
    $youtubeOn     = ($cfg['youtube_enabled'] ?? '') === 'on';
    $youtubeQuicOn = ($cfg['youtube_quic_enabled'] ?? '') === 'on';

    foreach (range(100, 106) as $rule) mwexec('ipfw delete ' . $rule . ' 2>/dev/null; true');

    if (in_array($profileName, ['preset_any', 'preset_auto'], true)) {
        foreach (zapret2_wan_devices() as $device) {
            mwexec('ipfw add 100 divert ' . $divertPort .
                ' tcp from any to any 80,443,1024-65535 out via ' . $device .
                ' not diverted not sockarg');
            mwexec('ipfw add 101 divert ' . $divertPort .
                ' udp from any to any 443,1024-65535 out via ' . $device .
                ' not diverted not sockarg');
            if ($profileName === 'preset_auto') {
                mwexec('ipfw add 103 divert ' . $divertPort .
                    ' tcp from any to any tcpflags syn,ack in recv ' . $device .
                    ' not diverted not sockarg');
                mwexec('ipfw add 104 divert ' . $divertPort .
                    ' tcp from any to any tcpflags fin in recv ' . $device .
                    ' not diverted not sockarg');
                mwexec('ipfw add 105 divert ' . $divertPort .
                    ' tcp from any to any tcpflags rst in recv ' . $device .
                    ' not diverted not sockarg');
                mwexec('ipfw add 106 divert ' . $divertPort .
                    ' udp from any 1024-19293,19345-49999,50101-65535 to any in recv ' . $device .
                    ' not diverted not sockarg');
            }
        }
        return;
    }

    // When any hostlist mode is on, use 'any' — dvtws2 filters by domain itself.
    // When both are off, optionally restrict to alias table(1).
    if ($discordOn || $youtubeOn) {
        $tcpDst = 'any';
    } elseif ($aliasName !== '' && zapret2_resolve_alias_to_table()) {
        $tcpDst = "'table(1)'";
    } else {
        $tcpDst = 'any';
        if ($aliasName !== '') {
            mwexec('ipfw table 1 flush 2>/dev/null; true');
        }
    }

    mwexec('ipfw add 100 divert ' . $divertPort .
        ' tcp from any to ' . $tcpDst . ' 80,443 out not diverted not sockarg');

    // UDP 443 (QUIC): add when Discord UDP or YouTube QUIC is enabled
    if ($discordUdpOn || $youtubeQuicOn) {
        mwexec('ipfw add 101 divert ' . $divertPort .
            ' udp from any to any 443 out not diverted not sockarg');
    }

    // Discord voice/video UDP ports (only when Discord UDP is on)
    if ($discordUdpOn) {
        mwexec('ipfw add 102 divert ' . $divertPort .
            ' udp from any to any 50000-65535 out not diverted not sockarg');
    }
}

function zapret2_remove_ipfw_rule(): void
{
    $rules = @file('/var/run/zapret2.ipfw-rules', FILE_IGNORE_NEW_LINES | FILE_SKIP_EMPTY_LINES) ?: [];
    if ($rules) {
        foreach ($rules as $rule) {
            if (ctype_digit($rule) && (int)$rule >= 12000 && (int)$rule < 13000) mwexec('ipfw delete ' . (int)$rule . ' 2>/dev/null; true');
        }
    } else {
        foreach (range(100, 106) as $rule) mwexec('ipfw delete ' . $rule . ' 2>/dev/null; true');
    }
    @unlink('/var/run/zapret2.ipfw-rules');
    mwexec('ipfw table 1 flush 2>/dev/null; true');
}

// ---------------------------------------------------------------------------
// Service control
// ---------------------------------------------------------------------------

function zapret2_is_running(): bool
{
    if (!file_exists(ZAPRET2_PID_FILE)) {
        return false;
    }
    $pid = (int) trim(file_get_contents(ZAPRET2_PID_FILE));
    if ($pid <= 0) {
        return false;
    }
    // POSIX signal 0: check process exists without sending a signal
    return posix_kill($pid, 0);
}

function zapret2_get_pids(): array
{
    $pids = [];
    $out = shell_exec('pgrep -f ' . escapeshellarg('dvtws2') . ' 2>/dev/null');
    if ($out !== null) {
        foreach (preg_split('/\s+/', trim($out)) as $pid) {
            if (ctype_digit($pid) && (int)$pid > 0) {
                $pids['dvtws2'][] = (int) $pid;
            }
        }
    }
    return $pids;
}

function zapret2_start(): bool
{
    if (zapret2_is_running()) {
        zapret2_log('already running, skipping start');
        return true;
    }

    $cfg = zapret2_get_config();
    if (in_array($cfg['profile'] ?? '', ['preset_any', 'preset_auto'], true) && !zapret2_validate_preset()) {
        return false;
    }
    if (strncmp($cfg['profile'] ?? '', 'flowseal:', 9) === 0) {
        zapret2_apply_fakes($cfg);
        // Validate the selected source and ports before touching IPFW.
        zapret2_build_command();
        $selected = zapret2_flowseal_profiles()[substr($cfg['profile'], 9)];
        zapret2_flowseal_ports($selected, $cfg, 'tcp');
        zapret2_flowseal_ports($selected, $cfg, 'udp');
    }
    zapret2_log('loading kernel modules');
    zapret2_load_kernel_modules();

    zapret2_log('configuring IPFW sysctls');
    zapret2_set_ipfw_sysctls();

    zapret2_log('adding IPFW divert rule');
    try {
        zapret2_add_ipfw_rule();
    } catch (Throwable $error) {
        zapret2_log('IPFW setup failed: ' . $error->getMessage());
        zapret2_remove_ipfw_rule();
        zapret2_reset_ipfw_sysctls();
        return false;
    }

    $cfg = zapret2_get_config();
    if (($cfg['discord_enabled'] ?? '') === 'on') {
        zapret2_write_discord_hostlist();
        zapret2_log('discord hostlist written to ' . ZAPRET2_DISCORD_HOSTLIST);
    }
    if (($cfg['youtube_enabled'] ?? '') === 'on') {
        zapret2_write_youtube_hostlist();
        zapret2_log('youtube hostlist written to ' . ZAPRET2_YOUTUBE_HOSTLIST);
    }

    $cmd = zapret2_build_command();
    zapret2_log('starting dvtws2: ' . $cmd);

    $ret = mwexec($cmd . ' >> ' . escapeshellarg(ZAPRET2_LOG_FILE) . ' 2>&1');
    if ($ret === 0) {
        for ($attempt = 0; $attempt < 10 && !zapret2_is_running(); $attempt++) usleep(100000);
    }
    if ($ret !== 0 || !zapret2_is_running()) {
        zapret2_log('dvtws2 failed to start; removing divert rules');
        zapret2_remove_ipfw_rule();
        zapret2_reset_ipfw_sysctls();
        return false;
    }
    if (($cfg['profile'] ?? '') === 'preset_any' && is_file('/usr/local/share/zapret2/check-preset-updates.sh')) {
        mwexec('/bin/sh /usr/local/share/zapret2/check-preset-updates.sh >> ' .
            escapeshellarg(ZAPRET2_LOG_FILE) . ' 2>&1');
    }
    return true;
}

function zapret2_stop(): bool
{
    // Kill by PID file first
    if (file_exists(ZAPRET2_PID_FILE)) {
        $pid = (int) trim(file_get_contents(ZAPRET2_PID_FILE));
        if ($pid > 0 && posix_kill($pid, SIGTERM)) {
            zapret2_log('sent SIGTERM to dvtws2 pid ' . $pid);
            for ($i = 0; $i < 6; $i++) {
                usleep(500000);
                if (!posix_kill($pid, 0)) {
                    break;
                }
            }
            if (posix_kill($pid, 0)) {
                posix_kill($pid, SIGKILL);
                zapret2_log('sent SIGKILL to dvtws2 pid ' . $pid);
            }
        }
        @unlink(ZAPRET2_PID_FILE);
    }

    zapret2_remove_ipfw_rule();
    zapret2_reset_ipfw_sysctls();
    zapret2_log('stopped');
    return true;
}

function zapret2_restart(): bool
{
    $cfg = zapret2_get_config();
    if (in_array($cfg['profile'] ?? '', ['preset_any', 'preset_auto'], true) && !zapret2_validate_preset()) {
        return false;
    }
    zapret2_stop();
    sleep(1);
    return zapret2_start();
}

// ---------------------------------------------------------------------------
// Status
// ---------------------------------------------------------------------------

function zapret2_get_status(): array
{
    $cfg     = zapret2_get_config();
    $running = zapret2_is_running();
    $pids    = zapret2_get_pids();

    // Read last 20 lines of log
    $logLines = [];
    if (file_exists(ZAPRET2_LOG_FILE)) {
        $logLines = array_slice(file(ZAPRET2_LOG_FILE, FILE_IGNORE_NEW_LINES | FILE_SKIP_EMPTY_LINES), -20);
    }

    return [
        'enabled'         => ($cfg['enabled'] ?? '') === 'on',
        'running'         => $running,
        'pids'            => $pids,
        'profile'         => $cfg['profile'] ?? 'default',
        'divert_port'     => $cfg['divert_port'] ?? ZAPRET2_DIVERT_PORT,
        'alias_name'      => $cfg['alias_name'] ?? '',
        'discord_enabled' => ($cfg['discord_enabled'] ?? '') === 'on',
        'discord_udp'     => ($cfg['discord_udp_enabled'] ?? '') === 'on',
        'youtube_enabled' => ($cfg['youtube_enabled'] ?? '') === 'on',
        'youtube_quic'    => ($cfg['youtube_quic_enabled'] ?? '') === 'on',
        'log_tail'        => $logLines,
    ];
}

function zapret2_status_html(): string
{
    $s = zapret2_get_status();

    $enabledBadge = $s['enabled']
        ? '<span class="badge bg-success">Enabled</span>'
        : '<span class="badge bg-secondary">Disabled</span>';

    $runningBadge = $s['running']
        ? '<span class="badge bg-success">Running</span>'
        : '<span class="badge bg-danger">Stopped</span>';

    $pidStr = '';
    foreach ($s['pids'] as $proc => $pidList) {
        $pidStr .= htmlspecialchars($proc) . ': ' . implode(', ', array_map('htmlspecialchars', $pidList)) . '<br>';
    }
    if ($pidStr === '') {
        $pidStr = '<em>none</em>';
    }

    $logHtml = '';
    foreach (array_reverse($s['log_tail']) as $line) {
        $logHtml .= htmlspecialchars($line) . "\n";
    }

    $divertPort    = htmlspecialchars((string) $s['divert_port']);
    $profileDisplay = htmlspecialchars((string) $s['profile']);
    $aliasDisplay  = $s['alias_name'] !== '' ? htmlspecialchars($s['alias_name']) : '<em>none</em>';
    $discordDisplay = $s['discord_enabled']
        ? ('TCP ' . ($s['discord_udp'] ? '+ UDP' : 'only'))
        : '<em>off</em>';
    $youtubeDisplay = $s['youtube_enabled']
        ? ('TCP ' . ($s['youtube_quic'] ? '+ QUIC' : 'only'))
        : '<em>off</em>';

    return <<<HTML
<div class="panel panel-default" id="zapret2-status-panel">
  <div class="panel-heading"><h2 class="panel-title">Zapret2 Status</h2></div>
  <div class="panel-body" style="padding:15px 20px">
    <dl class="dl-horizontal">
      <dt>Status</dt>
      <dd>{$enabledBadge} {$runningBadge}</dd>
      <dt>Profile</dt>
      <dd>{$profileDisplay}</dd>
      <dt>Divert Port</dt>
      <dd>{$divertPort}</dd>
      <dt>Alias (include)</dt>
      <dd>{$aliasDisplay}</dd>
      <dt>Discord</dt>
      <dd>{$discordDisplay}</dd>
      <dt>YouTube</dt>
      <dd>{$youtubeDisplay}</dd>
      <dt>Processes</dt>
      <dd>{$pidStr}</dd>
    </dl>
    <h4>Recent log entries</h4>
    <pre style="max-height:200px;overflow-y:auto;font-size:12px;padding:8px 12px">{$logHtml}</pre>
  </div>
</div>
HTML;
}

// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------

function zapret2_log(string $msg): void
{
    $line = '[' . date('Y-m-d H:i:s') . '] [zapret2] ' . $msg . "\n";
    file_put_contents(ZAPRET2_LOG_FILE, $line, FILE_APPEND);
}

// ---------------------------------------------------------------------------
// rc.conf.local management
// ---------------------------------------------------------------------------

function zapret2_set_rcconf(bool $enable): void
{
    $rcconf = '/etc/rc.conf.local';
    $key    = 'zapret2_enable';
    $val    = $enable ? 'YES' : 'NO';

    $lines = file_exists($rcconf) ? file($rcconf, FILE_IGNORE_NEW_LINES) : [];

    $found = false;
    foreach ($lines as &$line) {
        if (preg_match('/^\s*' . preg_quote($key, '/') . '\s*=/', $line)) {
            $line  = $key . '="' . $val . '"';
            $found = true;
            break;
        }
    }
    unset($line);

    if (!$found) {
        $lines[] = $key . '="' . $val . '"';
    }

    file_put_contents($rcconf, implode("\n", $lines) . "\n");
}

// ---------------------------------------------------------------------------
// Package hooks
// ---------------------------------------------------------------------------

function zapret2_install(): void
{
    // Create config directory
    if (!is_dir(ZAPRET2_CONF_DIR)) {
        mkdir(ZAPRET2_CONF_DIR, 0755, true);
    }

    // Create empty log file
    if (!file_exists(ZAPRET2_LOG_FILE)) {
        file_put_contents(ZAPRET2_LOG_FILE, '');
        chmod(ZAPRET2_LOG_FILE, 0640);
    }

    if (!is_file(ZAPRET2_FLOWSEAL_DIR . '/profiles.json') &&
        is_file('/usr/local/share/zapret2/update-flowseal.sh')) {
        $output = [];
        $result = 0;
        exec('/bin/sh /usr/local/share/zapret2/update-flowseal.sh 2>&1', $output, $result);
        if ($result !== 0) zapret2_log('Flowseal initial update failed: ' . implode(' ', $output));
    }

    // Make rc.d script executable
    $rcd = '/usr/local/etc/rc.d/zapret2';
    if (file_exists($rcd)) {
        chmod($rcd, 0555);
    }

    // Verify required backend files are present
    if (!file_exists(ZAPRET2_DVTWS_BIN)) {
        zapret2_log('WARNING: dvtws2 binary not found at ' . ZAPRET2_DVTWS_BIN . ' — install zapret2 backend first');
    }
    if (!file_exists(ZAPRET2_LUA_DIR . '/zapret-lib.lua')) {
        zapret2_log('WARNING: zapret-lib.lua not found in ' . ZAPRET2_LUA_DIR . ' — install zapret2 backend first');
    }
    if (!file_exists(ZAPRET2_LUA_DIR . '/zapret-antidpi.lua')) {
        zapret2_log('WARNING: zapret-antidpi.lua not found in ' . ZAPRET2_LUA_DIR . ' — install zapret2 backend first');
    }

    zapret2_log('package installed');
}

function zapret2_deinstall(): void
{
    zapret2_stop();
    zapret2_set_rcconf(false);
    zapret2_log('package deinstalled');
}

function zapret2_resync(): bool
{
    $cfg = zapret2_get_config();
    $enabled = ($cfg['enabled'] ?? '') === 'on';

    zapret2_set_rcconf($enabled);

    if ($enabled) {
        $success = zapret2_restart();
    } else {
        $success = zapret2_stop();
    }

    zapret2_log('resync: enabled=' . ($enabled ? 'yes' : 'no'));
    return $success;
}

// ---------------------------------------------------------------------------
// Profile auto-tester
// ---------------------------------------------------------------------------

// HTTP test targets — mirrors zapret-discord-youtube targets.txt
define('ZAPRET2_HTTP_TARGETS', serialize([
    'DiscordMain'          => 'https://discord.com',
    'DiscordGateway'       => 'https://gateway.discord.gg',
    'DiscordCDN'           => 'https://cdn.discordapp.com',
    'DiscordUpdates'       => 'https://updates.discord.com',
    'YouTubeWeb'           => 'https://www.youtube.com',
    'YouTubeShort'         => 'https://youtu.be',
    'YouTubeImage'         => 'https://i.ytimg.com',
    'YouTubeVideoRedirect' => 'https://redirector.googlevideo.com',
    'GoogleMain'           => 'https://www.google.com',
    'GoogleGstatic'        => 'https://www.gstatic.com',
    'CloudflareWeb'        => 'https://www.cloudflare.com',
    'CloudflareCDN'        => 'https://cdnjs.cloudflare.com',
]));

define('ZAPRET2_PING_TARGETS', serialize([
    'CloudflareDNS1111' => '1.1.1.1',
    'CloudflareDNS1001' => '1.0.0.1',
    'GoogleDNS8888'     => '8.8.8.8',
    'GoogleDNS8844'     => '8.8.4.4',
    'Quad9DNS9999'      => '9.9.9.9',
]));

// DPI suite URL — fetched at test time from hyperion-cs project
define('ZAPRET2_DPI_SUITE_URL', 'https://hyperion-cs.github.io/dpi-checkers/ru/tcp-16-20/suite.v2.json');

function zapret2_test_profile(string $profile, array $cfg, string $testMode): array
{
    global $config;

    $testCfg           = $cfg;
    $testCfg['profile'] = $profile;
    $config['installedpackages']['zapret2']['config'][0] = $testCfg;

    zapret2_stop();
    sleep(1);
    $started = zapret2_start();

    $results = ['started' => $started];

    if ($started) {
        sleep(2);
        if ($testMode === 'http') {
            $results['http']  = zapret2_run_http_test();
        } elseif ($testMode === 'dpi') {
            $results['dpi']   = zapret2_run_dpi_test();
        }
    }

    $config['installedpackages']['zapret2']['config'][0] = $cfg;

    return $results;
}

function zapret2_run_http_test(): array
{
    $httpTargets = unserialize(ZAPRET2_HTTP_TARGETS);
    $pingTargets = unserialize(ZAPRET2_PING_TARGETS);
    $results     = [];

    foreach ($httpTargets as $name => $url) {
        $results[$name] = [
            'url'   => $url,
            'http'  => zapret2_curl_check($url, ''),
            'tls12' => zapret2_curl_check($url, 'tls12'),
            'tls13' => zapret2_curl_check($url, 'tls13'),
            'ping'  => zapret2_ping_check(parse_url($url, PHP_URL_HOST)),
        ];
    }

    foreach ($pingTargets as $name => $ip) {
        $results[$name] = [
            'url'  => $ip,
            'ping' => zapret2_ping_check($ip),
        ];
    }

    return $results;
}

function zapret2_curl_check(string $url, string $tlsMode): array
{
    $timeout  = 5;
    $baseArgs = '-s -I -o /dev/null -w "%{http_code}" --max-time ' . $timeout
              . ' --connect-timeout ' . $timeout;

    $tlsArgs = match ($tlsMode) {
        'tls12' => ' --tlsv1.2 --tls-max 1.2',
        'tls13' => ' --tlsv1.3 --tls-max 1.3',
        default => ' --http1.1',
    };

    $cmd    = 'curl ' . $baseArgs . $tlsArgs . ' ' . escapeshellarg($url) . ' 2>&1';
    $output = [];
    $retval = 0;
    exec($cmd, $output, $retval);

    $raw    = trim(implode('', $output));
    $code   = (int) preg_replace('/\D.*/', '', $raw);
    $stderr = preg_replace('/^\d+/', '', $raw);

    if (stripos($stderr, 'does not support') !== false
        || stripos($stderr, 'not supported') !== false
        || stripos($stderr, 'unsupported') !== false
        || $retval === 35) {
        return ['status' => 'UNSUP', 'code' => 0];
    }

    if ($retval === 0 && $code >= 100 && $code < 600) {
        return ['status' => 'OK', 'code' => $code];
    }

    return ['status' => 'FAIL', 'code' => $code];
}

function zapret2_ping_check(string $host): array
{
    $output = [];
    $retval = 0;
    exec('ping -c 1 -W 2000 ' . escapeshellarg($host) . ' 2>/dev/null', $output, $retval);

    if ($retval !== 0) {
        return ['ok' => false, 'ms' => null];
    }

    foreach ($output as $line) {
        if (preg_match('/time[=<]([\d.]+)\s*ms/i', $line, $m)) {
            return ['ok' => true, 'ms' => (int) round((float) $m[1])];
        }
    }

    return ['ok' => false, 'ms' => null];
}

function zapret2_run_dpi_test(): array
{
    // Fetch test suite from hyperion-cs
    $suiteJson = @file_get_contents(ZAPRET2_DPI_SUITE_URL);
    if ($suiteJson === false) {
        return ['error' => 'Failed to fetch DPI suite from ' . ZAPRET2_DPI_SUITE_URL];
    }

    $suite = json_decode($suiteJson, true);
    if (!is_array($suite)) {
        return ['error' => 'Invalid DPI suite JSON'];
    }

    // Write 64KB random payload to temp file
    $payloadFile = tempnam('/tmp', 'zapret2_dpi_');
    $payload     = random_bytes(65536);
    file_put_contents($payloadFile, $payload);

    $results  = [];
    $timeout  = 5;

    foreach (array_slice($suite, 0, 20) as $target) {
        $host     = $target['host'] ?? '';
        $id       = $target['id']   ?? $host;
        $provider = ($target['country'] ?? '') . ' ' . ($target['provider'] ?? '');
        if ($host === '') {
            continue;
        }

        $row = ['host' => $host, 'label' => trim($provider . ' ' . $id), 'checks' => []];

        foreach (['http' => '--http1.1', 'tls12' => '--tlsv1.2 --tls-max 1.2', 'tls13' => '--tlsv1.3 --tls-max 1.3'] as $mode => $tlsArg) {
            $cmd    = 'curl -s -X POST --data-binary @' . escapeshellarg($payloadFile)
                    . ' -w "%{http_code} %{size_upload} %{size_download} %{time_total}"'
                    . ' -o /dev/null -m ' . $timeout . ' ' . $tlsArg
                    . ' ' . escapeshellarg('https://' . $host) . ' 2>/dev/null';
            $out    = [];
            $retval = 0;
            exec($cmd, $out, $retval);

            $parts    = preg_split('/\s+/', trim(implode('', $out)));
            $code     = (int) ($parts[0] ?? 0);
            $upBytes  = (int) ($parts[1] ?? 0);
            $downBytes = (int) ($parts[2] ?? 0);
            $timeSec  = (float) str_replace(',', '.', $parts[3] ?? '0');

            // DPI freeze pattern: sent data, got nothing, timed out
            $frozen = $upBytes > 1000 && $downBytes === 0 && $timeSec >= ($timeout - 0.5) && $retval !== 0;

            if ($retval === 35 || $retval === 4) {
                $status = 'UNSUP';
            } elseif ($frozen) {
                $status = 'BLOCKED';
            } elseif ($retval === 0 && $code >= 100) {
                $status = 'OK';
            } else {
                $status = 'FAIL';
            }

            $row['checks'][$mode] = [
                'status'    => $status,
                'code'      => $code,
                'up_kb'     => round($upBytes / 1024, 1),
                'down_kb'   => round($downBytes / 1024, 1),
                'time_ms'   => (int) round($timeSec * 1000),
            ];
        }

        $results[] = $row;
    }

    @unlink($payloadFile);

    return $results;
}

// ---------------------------------------------------------------------------
// CLI entry point (when invoked directly as: php zapret2.inc <cmd>)
// ---------------------------------------------------------------------------

if (php_sapi_name() === 'cli' && isset($argv[0]) && basename($argv[0]) === 'zapret2.inc') {
    // Load pfSense environment
    if (file_exists('/etc/inc/globals.inc')) {
        require_once('/etc/inc/globals.inc');
        require_once('/etc/inc/config.inc');
        require_once('/etc/inc/functions.inc');
    }

    $cmd = $argv[1] ?? 'status';
    switch ($cmd) {
        case 'start':
            exit(zapret2_start() ? 0 : 1);
        case 'stop':
            exit(zapret2_stop() ? 0 : 1);
        case 'restart':
            exit(zapret2_restart() ? 0 : 1);
        case 'status':
            $s = zapret2_get_status();
            echo 'enabled: '      . ($s['enabled'] ? 'yes' : 'no') . "\n";
            echo 'running: '      . ($s['running'] ? 'yes' : 'no') . "\n";
            echo 'profile: '      . $s['profile'] . "\n";
            echo 'divert_port: '  . $s['divert_port'] . "\n";
            $allPids = [];
            foreach ($s['pids'] as $proc => $pidList) {
                $allPids[] = $proc . ':' . implode(',', $pidList);
            }
            echo 'pids: ' . (implode(' ', $allPids) ?: 'none') . "\n";
            exit(0);
        case 'configtest':
            $exitCode = 0;
            if (!file_exists(ZAPRET2_DVTWS_BIN)) {
                fwrite(STDERR, 'ERROR: dvtws2 not found at ' . ZAPRET2_DVTWS_BIN . "\n");
                $exitCode = 1;
            } elseif (!is_executable(ZAPRET2_DVTWS_BIN)) {
                fwrite(STDERR, 'ERROR: dvtws2 is not executable at ' . ZAPRET2_DVTWS_BIN . "\n");
                $exitCode = 1;
            }
            if (!file_exists(ZAPRET2_LUA_DIR . '/zapret-lib.lua')) {
                fwrite(STDERR, 'ERROR: zapret-lib.lua not found in ' . ZAPRET2_LUA_DIR . "\n");
                $exitCode = 1;
            }
            if (!file_exists(ZAPRET2_LUA_DIR . '/zapret-antidpi.lua')) {
                fwrite(STDERR, 'ERROR: zapret-antidpi.lua not found in ' . ZAPRET2_LUA_DIR . "\n");
                $exitCode = 1;
            }
            if ($exitCode !== 0) {
                exit($exitCode);
            }
            echo 'OK: ' . zapret2_build_command_dry() . "\n";
            exit(0);
        default:
            fwrite(STDERR, "Usage: zapret2.inc [start|stop|restart|status|configtest]\n");
            exit(1);
    }
}
