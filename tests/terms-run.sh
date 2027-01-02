#!/bin/bash
# Container side of make terms: throughput. Each terminal runs cat on the loads of make
# profile (tests/profgen.py), ROUNDS times (3). Prints the median in MB/s, as cat sees
# it. LOADS picks the loads.
set -u
ROUNDS=${ROUNDS:-3}
LOADS=${LOADS:-text sgr cjk yes seq screen}
. /src/mwt/tests/terms-lib.sh
mkdir -p "$W/gen"
python3 "$W/mwt-tree/tests/profgen.py" "$W/gen" /nonexistent || exit 1
cat >"$DIR/cat.sh" <<'S'
#!/bin/sh
sleep 1
sz=$(stty size); t0=$(date +%s%N); cat "$1"; t1=$(date +%s%N)
echo "$sz $((t1 - t0))" >"$2.tmp"; mv "$2.tmp" "$2"
S
chmod +x "$DIR/cat.sh"
echo "MB/s of cat, median of $ROUNDS"
printf '%-10s %-9s' terminal grid; for l in $LOADS; do printf '%8s' "$l"; done; echo
for t in $TERMS; do
	line=""; grid=""
	for l in $LOADS; do
		f=$W/gen/$l; size=$(stat -c %s "$f"); vals=""
		for r in $(seq "$ROUNDS"); do
			out=$DIR/res; rm -f "$out"
			(launch "$t" "$DIR/cat.sh" "$f" "$out") >"$DIR/$t.log" 2>&1 &
			pid=$!
			for i in $(seq 1800); do [ -e "$out" ] && break; sleep 0.1; done
			if [ -e "$out" ]; then
				read -r rows cols ns <"$out"; grid=${cols}x$rows
				vals="$vals $(awk -v s="$size" -v n="$ns" 'BEGIN { printf "%.1f", s / 1e6 / (n / 1e9) }')"
			else
				vals="$vals 0"
			fi
			kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null
			sleep 0.3
		done
		line="$line $(echo $vals | tr ' ' '\n' | sort -n | awk '{ v[NR] = $1 } END { printf "%8.1f", v[int((NR + 1) / 2)] }')"
	done
	printf '%-10s %-9s%s\n' "$t" "$grid" "$line"
done
