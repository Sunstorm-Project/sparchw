#!/bin/sh
i=0
while test "$i" -lt 12; do
 echo "SAMPLE=$i"
 /usr/proc/bin/pstack 1275
 sleep 1
 i=`expr "$i" + 1`
done
