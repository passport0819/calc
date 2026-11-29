#!/bin/sh
# Measures the candidate models for calc's AI fallback against
# tests/ai/sentences.tsv. Started by hand (the key comes from the keyring and
# goes through no agent):
#   tools/ai-bench/bench.sh ROUND           all models of models-ROUND.txt, 2 runs each
#   tools/ai-bench/bench.sh --smoke ROUND   4 sentences per model, to see that it works
#   tools/ai-bench/bench.sh --smoke ROUND qwen gemini   only models whose id contains a word
# ROUND is round3, round4, ... (tools/ai-bench/models-ROUND.txt).
# Results: build/ai-bench/results-ROUND.jsonl (smoke: smoke-ROUND.jsonl),
# summary: tools/ai-bench/summarize.py
set -eu
ROOT="$(CDPATH='' cd -- "$(dirname -- "$0")/../.." && pwd)"
OUT="$ROOT/build/ai-bench"
mkdir -p "$OUT"
LIST="$ROOT/tests/ai/sentences.tsv"
CALC="$ROOT/build/calc"
[ -x "$CALC" ] || "$ROOT/bin/build" >/dev/null

SMOKE=no
if [ "${1:-}" = "--smoke" ]; then SMOKE=yes; shift; fi
ROUND="${1:-}"
MODELS="$ROOT/tools/ai-bench/models-$ROUND.txt"
if [ -z "$ROUND" ] || [ ! -f "$MODELS" ]; then
    echo "usage: $0 [--smoke] ROUND [words]   (ROUND: $(find "$ROOT/tools/ai-bench" -maxdepth 1 -name 'models-*.txt' | sed -n 's/^.*\/models-\(.*\)\.txt$/\1/p' | sort | tr '\n' ' '))"
    exit 2
fi
shift
if [ "$SMOKE" = yes ]; then RUNS=1; LIMIT="--limit 4"; FILE="$OUT/smoke-$ROUND.jsonl"
else RUNS=2; LIMIT=""; FILE="$OUT/results-$ROUND.jsonl"; fi
ONLY="$*"
PIDS=""
# A round may ask for the form instead of a free expression (round 5):
# a line "#form: convert" in its models file.
FORM=$(sed -n 's/^#form: *\([a-z]*\).*/\1/p' "$MODELS" | head -n 1)
FORM="${FORM:-expression}"
echo "=== form: $FORM"
: > "$FILE"

# model id, how much it may think (default, low, off), and "notemp" when it takes no temperature
while read -r MODEL REASONING TEMPERATURE; do
    case "$MODEL" in ''|'#'*) continue ;; esac
    if [ -n "$ONLY" ]; then
        MATCH=no
        for W in $ONLY; do case "$MODEL" in *"$W"*) MATCH=yes ;; esac; done
        [ "$MATCH" = yes ] || continue
    fi
    # All models at once, each with its own file and log: they run at
    # different providers, so one does not slow another down.
    SLUG=$(echo "$MODEL" | tr '/.' '__')
    : > "$OUT/part-$SLUG.jsonl"
    echo "=== $MODEL started (log: $OUT/part-$SLUG.log)"
    # shellcheck disable=SC2086
    ( "$CALC" --ai-bench "$LIST" --model "$MODEL" --runs "$RUNS" $LIMIT --reasoning "$REASONING" \
          --form "$FORM" ${TEMPERATURE:+--no-temperature} --out "$OUT/part-$SLUG.jsonl" > "$OUT/part-$SLUG.log" 2>&1 \
      && echo "=== $MODEL done" ) || echo "!!! $MODEL failed, see $OUT/part-$SLUG.log" &
    PIDS="$PIDS $!"
done < "$MODELS"

# Progress every 30 s until all are done.
running() { for P in $PIDS; do kill -0 "$P" 2>/dev/null && return 0; done; return 1; }
while running; do
    sleep 30
    running && echo "... $(cat "$OUT"/part-*.jsonl | wc -l) answers so far"
done
wait
cat "$OUT"/part-*.jsonl > "$FILE"
rm -f "$OUT"/part-*.jsonl
python3 -I "$ROOT/tools/ai-bench/summarize.py" "$FILE"
