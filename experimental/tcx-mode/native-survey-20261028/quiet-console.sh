#!/bin/sh
set -e
backup=/var/tmp/tcx-syslog.conf.before-quiet
restore=/var/tmp/tcx-console-restore.sh
if test -f "$backup"; then echo 'Existing backup; refusing to overwrite'; exit 1; fi
ps -p 324 -o args= | /usr/bin/grep '/usr/lib/saf/ttymon -g' >/dev/null
cp -p /etc/syslog.conf "$backup"
cat > "$restore" <<'RESTORE'
#!/bin/sh
set -e
cp -p /var/tmp/tcx-syslog.conf.before-quiet /etc/syslog.conf
kill -HUP 229
kill -CONT 324
printf 'Console login and syslog destinations restored.\n'
RESTORE
chmod 700 "$restore"
sed 's@/dev/sysmsg@/var/adm/tcx-console.log@g' "$backup" > /etc/syslog.conf
touch /var/adm/tcx-console.log
chmod 600 /var/adm/tcx-console.log
kill -HUP 229
kill -STOP 324
ps -p 324 -o pid,ppid,s,args
printf 'Restore: /var/tmp/tcx-console-restore.sh\n'
