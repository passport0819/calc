#!/bin/sh
# Measures the candidate models for calc's AI fallback against
# tests/ai/sentences.tsv. Started by hand (the key comes from the keyring and
# goes through no agent):
#   tools/ai-bench/bench.sh            all models, 2 runs each
#   tools/ai-bench/bench.sh --smoke    4 sentences per model, to see that it works
#   tools/ai-bench/bench.sh --smoke qwen gemini   only models whose id contains a word
# Results: build/ai-bench/results.jsonl, summary: tools/ai-bench/summarize.py
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
OUT="$ROOT/build/ai-bench"
mkdir -p "$OUT"
LIST="$ROOT/tests/ai/sentences.tsv"
CALC="$ROOT/build/calc"
[ -x "$CALC" ] || "$ROOT/bin/build" >/dev/null

if [ "${1:-}" = "--smoke" ]; then RUNS=1; LIMIT="--limit 4"; FILE="$OUT/smoke.jsonl"; shift
else RUNS=2; LIMIT=""; FILE="$OUT/results.jsonl"; fi
ONLY="$*"
PIDS=""
: > "$FILE"

# model id, how much it may think (default, low, off), and "notemp" when it takes no temperature
while read -r MODEL REASONING TEMPERATURE; do
    [ -z "$MODEL" ] && continue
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
          ${TEMPERATURE:+--no-temperature} --out "$OUT/part-$SLUG.jsonl" > "$OUT/part-$SLUG.log" 2>&1 \
      && echo "=== $MODEL done" ) || echo "!!! $MODEL failed, see $OUT/part-$SLUG.log" &
    PIDS="$PIDS $!"
done <<MODELS
google/gemma-4-26b-a4b-it off
mistralai/ministral-8b-2512 default
mistralai/mistral-small-3.2-24b-instruct default
openai/gpt-oss-20b low
qwen/qwen3.5-9b off
google/gemini-2.5-flash-lite off
openai/gpt-6-luna off notemp
anthropic/claude-haiku-5.5 off notemp
MODELS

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
