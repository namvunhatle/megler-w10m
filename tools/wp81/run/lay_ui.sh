#!/bin/bash
# cho ban build "WP8.1 interface" cua HEAD roi tai ve ui_<id>
H=$(git -C ~/Work/megler-w10m rev-parse HEAD); R=
for i in 1 2 3 4 5 6; do R=$(gh run list -R namvunhatle/megler-w10m -w "WP8.1 interface" -c $H -L 1 --json databaseId -q '.[0].databaseId'); [ -n "$R" ] && break; sleep 3; done
timeout 80 gh run watch $R -R namvunhatle/megler-w10m --exit-status -i 5 >/dev/null 2>&1; echo "run $R rc=$?"
D=~/Work/mi4win10/port81/tmp_megler/ui_$R; mkdir -p $D
gh run download $R -R namvunhatle/megler-w10m -n stage -D $D/stage && echo $D || gh run view $R -R namvunhatle/megler-w10m --log-failed | grep -E 'error|LNK' | cut -c1-260 | head -40
