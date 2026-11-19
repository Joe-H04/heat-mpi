#!/usr/bin/env bash
# Checks that a parallel decomposition writes exactly the same field file as the
# serial version (bit for bit, with cmp), for several cases, grid sizes N and
# process counts P. N-1 not divisible by P is included (uneven strips).
#
# usage:  scripts/check_decomp.sh [strips|blocks]
#
# By default the parallel runs use this VM only. To run them across the cluster:
#   MPIRUN="mpirun --hostfile $HOME/hosts --map-by node \
#     --mca oob_tcp_if_include tailscale0 --mca btl_tcp_if_include tailscale0 --mca btl tcp,self" \
#     scripts/check_decomp.sh strips
# The first host in the hostfile must be the VM you run this script on, because
# rank 0 writes the output file on its own machine.
#
# Other settings (environment variables): NS, PS, CASES, STEPS
set -u
DECOMP=${1:-strips}
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
EXE="$ROOT/build/heat"
MPIRUN=${MPIRUN:-"mpirun --oversubscribe"}
NS=${NS:-"8 9 17 64 101 256"}
PS=${PS:-"1 2 3 4"}
CASES=${CASES:-"1 2 V"}
STEPS=${STEPS:-50}
R=0.24
TMP="${TMPDIR:-/tmp}/heat_check_$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT

pass=0; fail=0
echo "checking --decomp $DECOMP against serial (r=$R, steps=$STEPS)"
for c in $CASES; do
  for N in $NS; do
    rm -f "$TMP/ref.bin"
    if ! "$EXE" --case "$c" --N "$N" --r "$R" --steps "$STEPS" --out "$TMP/ref.bin" > /dev/null; then
      echo "serial run failed (case=$c N=$N)"; exit 1
    fi
    for P in $PS; do
      rm -f "$TMP/par.bin"
      if $MPIRUN -np "$P" "$EXE" --decomp "$DECOMP" --case "$c" --N "$N" --r "$R" \
           --steps "$STEPS" --out "$TMP/par.bin" > "$TMP/par.log" 2>&1 \
         && cmp -s "$TMP/ref.bin" "$TMP/par.bin"; then
        pass=$((pass + 1))
        printf "OK    case=%s N=%-4s P=%s\n" "$c" "$N" "$P"
      else
        fail=$((fail + 1))
        if [ -f "$TMP/par.bin" ]; then
          why=$(python3 "$ROOT/scripts/compare_fields.py" "$TMP/ref.bin" "$TMP/par.bin")
        else
          why="run failed: $(tail -n 3 "$TMP/par.log" | tr '\n' ' ')"
        fi
        printf "FAIL  case=%s N=%-4s P=%s  %s\n" "$c" "$N" "$P" "$why"
      fi
    done
  done
done
echo "passed: $pass   failed: $fail"
[ "$fail" -eq 0 ]
