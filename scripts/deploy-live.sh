#!/bin/sh
# Apply a staged checkout on pfSense, keeping a tar backup for rollback.
set -eu
SOURCE=${1:?staged project directory required}
BACKUP=${2:?backup archive required}
[ -f "$SOURCE/files/usr/local/www/zapret2/zapret2.php" ]
[ -f "$BACKUP" ]

rollback()
{
    echo 'Deployment failed; restoring previous Zapret2 files' >&2
    rm -rf /usr/local/etc/zapret2/flowseal
    rm -f /usr/local/share/zapret2/convert.php /usr/local/share/zapret2/update-flowseal.sh /usr/local/share/zapret2/update-backend.php
    tar -xzf "$BACKUP" -C /
}
trap rollback EXIT

install -m 0644 "$SOURCE/files/usr/local/www/zapret2/zapret2.php" /usr/local/www/zapret2/zapret2.php
install -m 0644 "$SOURCE/files/usr/local/pkg/zapret2/includes/zapret2.inc" /usr/local/pkg/zapret2/includes/zapret2.inc
install -m 0555 "$SOURCE/scripts/healthcheck.sh" /usr/local/share/zapret2/healthcheck.sh
install -m 0644 "$SOURCE/scripts/convert.php" /usr/local/share/zapret2/convert.php
install -m 0555 "$SOURCE/scripts/update-flowseal.sh" /usr/local/share/zapret2/update-flowseal.sh
install -m 0644 "$SOURCE/scripts/update-backend.php" /usr/local/share/zapret2/update-backend.php

sh /usr/local/share/zapret2/update-flowseal.sh
sh /usr/local/share/zapret2/configtest.sh
php "$SOURCE/tests/pfsense_dry_run.php" /usr/local/etc/zapret2/flowseal /usr/local/pkg/zapret2/includes/zapret2.inc

if [ -s /var/run/zapret2.pid ]; then
    service zapret2 onerestart
fi
trap - EXIT
echo 'Zapret2 deployment completed.'
