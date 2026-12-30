#!/bin/bash
# cho ban build "WP8.1 core" cua HEAD roi tai ve core_<id>/{stage,guest}
H=$(git -C ~/Work/megler-w10m rev-parse HEAD); R=
for i in 1 2 3 4 5 6 7 8; do R=$(gh run list -R namvunhatle/megler-w10m -w "WP8.1 core" -c $H -L 1 --json databaseId -q '.[0].databaseId'); [ -n "$R" ] && break; sleep 3; done
timeout 400 gh run watch $R -R namvunhatle/megler-w10m --exit-status -i 6 >/dev/null 2>&1; rc=$?; echo "run $R rc=$rc"
D=~/Work/mi4win10/port81/tmp_megler/core_$R
if [ $rc = 0 ]; then mkdir -p $D; for n in stage guest; do gh run download $R -R namvunhatle/megler-w10m -n $n -D $D/$n & done; wait; echo $D; else gh run view $R -R namvunhatle/megler-w10m --log-failed | grep -iE 'error|unresolved' | cut -c1-240 | sort -u | head -30; fi
