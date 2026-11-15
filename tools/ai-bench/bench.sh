#!/bin/sh
# Measures the candidate models for calc's AI fallback against
# tests/ai/sentences.tsv. Started by hand (the key comes from the keyring and
# goes through no agent):
#   tools/ai-bench/bench.sh            all models, 2 runs each
#   tools/ai-bench/bench.sh --smoke    4 sentences per model, to see that it works
# Results: build/ai-bench/results.jsonl, summary: tools/ai-bench/summarize.py
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
OUT="$ROOT/build/ai-bench"
mkdir -p "$OUT"
LIST="$ROOT/tests/ai/sentences.tsv"
CALC="$ROOT/build/calc"
[ -x "$CALC" ] || "$ROOT/bin/build" >/dev/null

if [ "${1:-}" = "--smoke" ]; then RUNS=1; LIMIT="--limit 4"; FILE="$OUT/smoke.jsonl"
else RUNS=2; LIMIT=""; FILE="$OUT/results.jsonl"; fi
: > "$FILE"

# model id and whether it thinks before answering
while read -r MODEL REASONING; do
    [ -z "$MODEL" ] && continue
    echo "=== $MODEL"
    FLAG=""
    [ "$REASONING" = "yes" ] && FLAG="--reasoning"
    # shellcheck disable=SC2086
    "$CALC" --ai-bench "$LIST" --model "$MODEL" --runs "$RUNS" $LIMIT $FLAG --out "$FILE" || echo "!!! $MODEL failed"
done <<MODELS
google/gemma-4-26b-a4b-it no
mistralai/ministral-8b-2512 no
mistralai/mistral-small-3.2-24b-instruct no
openai/gpt-oss-20b yes
qwen/qwen3.5-9b no
google/gemini-2.5-flash-lite no
openai/gpt-6-luna no
anthropic/claude-haiku-5.5 no
MODELS

python3 -I "$ROOT/tools/ai-bench/summarize.py" "$FILE"
