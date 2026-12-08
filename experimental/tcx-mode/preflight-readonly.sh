#!/bin/sh
# Inventory only. Do not start/stop services, load modules, or open /dev/fb.
/usr/bin/hostname
/usr/bin/uname -a
/usr/bin/date
/usr/bin/id
/usr/bin/ps -ef | /usr/bin/egrep 'Xsun|scummvm|tcx|sst_fbctl'
/usr/sbin/modinfo | /usr/bin/egrep 'tcx|sst_fbctl'
/usr/bin/ls -l /devices/pseudo/sst_fbctl@0:sst_fbctl /kernel/drv/sst_fbctl /platform/sun4m/kernel/drv/tcx
/usr/bin/cksum /kernel/drv/sst_fbctl /platform/sun4m/kernel/drv/tcx
/usr/sbin/prtconf -v
