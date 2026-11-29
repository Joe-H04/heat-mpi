#!/usr/bin/env bash
# Live demo (project Section 10): runs case 1 and case 2 on the cluster with
# snapshots, checks each final field against a 1-process run (bit for bit),
# draws it in the terminal, and serves the 2D heat-map viewer (demo/index.html).
#
# usage (on heat-mac, as mpi, from ~/heat):
#   scripts/demo.sh                          # defaults below
#   scripts/demo.sh --N 256 --P 6 --decomp blocks --map slot
#   scripts/demo.sh --cases 2 --T 0.2 --no-serve
#
# options: --N <int> --T <time> --P <procs> --decomp strips|blocks
#          --map node|slot --frames <int> --cases "1 2" --no-serve --port <int>
# environment: HOSTFILE (default ~/hosts), MCA (default: use tailscale0)
set -u

N=128; T=0.1; P=8; DECOMP=strips; MAP=node; FRAMES=60; CASES="1 2"; SERVE=1; PORT=8000
while [ $# -gt 0 ]; do
  case "$1" in
    --N) N=$2; shift 2 ;;
    --T) T=$2; shift 2 ;;
    --P) P=$2; shift 2 ;;
    --decomp) DECOMP=$2; shift 2 ;;
    --map) MAP=$2; shift 2 ;;
    --frames) FRAMES=$2; shift 2 ;;
    --cases) CASES=$2; shift 2 ;;
    --port) PORT=$2; shift 2 ;;
    --no-serve) SERVE=0; shift ;;
    *) echo "unknown option $1"; exit 1 ;;
  esac
done

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
EXE="$ROOT/build/heat"
DATA="$ROOT/demo/data"
HOSTFILE=${HOSTFILE:-$HOME/hosts}
MCA=${MCA-"--mca oob_tcp_if_include tailscale0 --mca btl_tcp_if_include tailscale0 --mca btl tcp,self"}
R=0.24
mkdir -p "$DATA"
rm -f "$DATA"/case*.snap "$DATA"/case*.json "$DATA"/case*.bin "$DATA"/runs.json

now() { date +%s.%N; }

# Which machine each rank runs on: one tiny run of `hostname` with exactly the same
# mpirun options as the solver (same hostfile, --map-by and -np, so the same placement).
# Only for the viewer's labels; the solver itself is not changed.
# shellcheck disable=SC2086,SC2016
PLACEMENT=$(mpirun --hostfile "$HOSTFILE" --map-by "$MAP" -np "$P" $MCA \
              bash -c 'echo "$OMPI_COMM_WORLD_RANK $(hostname)"' 2>/dev/null | sort -n | awk '{print $2}' | paste -sd, -)
echo "ranks -> machines: ${PLACEMENT:-(not available)}"

for c in $CASES; do
  echo
  echo "================ Case $c   N=$N  T=$T  P=$P  --decomp $DECOMP  --map-by $MAP ================"
  echo "+ mpirun --hostfile $HOSTFILE --map-by $MAP -np $P ... heat --decomp $DECOMP --case $c --N $N --r $R --T $T"
  t0=$(now)
  # shellcheck disable=SC2086
  mpirun --hostfile "$HOSTFILE" --map-by "$MAP" -np "$P" $MCA "$EXE" --decomp "$DECOMP" \
         --case "$c" --N "$N" --r "$R" --T "$T" --out "$DATA/case$c.bin" \
         --snap "$DATA/case$c.snap" --frames "$FRAMES" | tee "$DATA/case$c.cluster.txt"
  status=${PIPESTATUS[0]}
  t1=$(now)
  if [ "$status" -ne 0 ]; then echo "cluster run failed"; exit 1; fi
  awk -v a="$t0" -v b="$t1" 'BEGIN { printf "cluster wall time: %.1f s\n", b - a }'

  echo "+ heat --decomp serial --case $c ... (1 process, for comparison)"
  "$EXE" --case "$c" --N "$N" --r "$R" --T "$T" --out "$DATA/case${c}_serial.bin" | tee "$DATA/case$c.serial.txt"

  if cmp -s "$DATA/case$c.bin" "$DATA/case${c}_serial.bin"; then
    identical=true;  echo ">>> bit-identical to the 1-process run (cmp)"
  else
    identical=false; echo ">>> DIFFERENT from the 1-process run:"; \
      python3 "$ROOT/scripts/compare_fields.py" "$DATA/case$c.bin" "$DATA/case${c}_serial.bin"
  fi

  # add the check and the 1-process time to the description the viewer reads
  python3 - "$DATA/case$c.snap.json" "$DATA/case$c.serial.txt" "$identical" "$PLACEMENT" << 'PY'
import json, sys
meta_path, serial_txt, identical = sys.argv[1], sys.argv[2], sys.argv[3] == "true"
meta = json.load(open(meta_path))
placement = [h for h in sys.argv[4].split(",") if h]
if len(placement) == meta["P"]:
    meta["rank_hosts"] = placement          # machine of rank 0, 1, ..., P-1
line = [l for l in open(serial_txt) if l.startswith("decomp=")][-1]
kv = dict(t.split("=", 1) for t in line.split() if "=" in t)
meta["identical"] = identical
meta["serial_t_total"] = float(kv["t_total"])
json.dump(meta, open(meta_path, "w"))
PY

  python3 "$ROOT/scripts/show_field.py" "$DATA/case$c.bin" "$N" --cells 28 \
          --title "Case $c at T = $T (computed on the cluster)" --png "$DATA/case$c.png"
done

# list the runs for the viewer
python3 - "$DATA" << 'PY'
import glob, json, os, sys
d = sys.argv[1]
runs = [{"snap": os.path.basename(m)[:-5], "meta": os.path.basename(m)}
        for m in sorted(glob.glob(os.path.join(d, "case*.snap.json")))]
json.dump(runs, open(os.path.join(d, "runs.json"), "w"))
PY

if [ "$SERVE" -eq 1 ]; then
  echo
  echo "Viewer: open one of these on the Mac (Ctrl+C here to stop the server):"
  for ip in $(hostname -I); do
    case "$ip" in *:*) ;; *) echo "    http://$ip:$PORT/" ;; esac
  done
  # serve demo/ with caching off, so the browser never mixes old and new files
  cd "$ROOT/demo" && python3 - "$PORT" << 'PY'
import http.server, sys
class NoCache(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()
http.server.ThreadingHTTPServer(("", int(sys.argv[1])), NoCache).serve_forever()
PY
fi
