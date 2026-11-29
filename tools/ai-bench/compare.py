"""Compares two measured rounds of one model sentence by sentence.

python3 -I tools/ai-bench/compare.py A.jsonl B.jsonl [MODEL]
Prints the verdicts of both, the sentences whose verdicts differ, and the
reasons calc gave for refusing an answer in B. Nothing goes out.
"""
import collections
import json
import sys


def load(path, model):
    with open(path, encoding="utf-8") as lines:
        rows = [json.loads(l) for l in lines if l.strip()]
    return [r for r in rows if not model or r["model"] == model]


def main():
    a_path, b_path = sys.argv[1], sys.argv[2]
    model = sys.argv[3] if len(sys.argv) > 3 else None
    a, b = load(a_path, model), load(b_path, model)
    for name, rows in (("A " + a_path, a), ("B " + b_path, b)):
        c = collections.Counter(r["verdict"] for r in rows)
        calc = [r for r in rows if r["expected"]]
        hits = sum(1 for r in calc if r["verdict"] == "hit")
        cost = sum(r["cost"] for r in rows if r["cost"] and r["cost"] > 0)
        ms = sorted(r["ms"] for r in rows)
        print(f"{name}: {len(rows)} answers, hits {hits}/{len(calc)} = {100 * hits / max(1, len(calc)):.1f} %, "
              f"median {ms[len(ms) // 2] if ms else 0} ms, cost {cost:.4f} USD")
        print("   ", dict(sorted(c.items())))
    key = lambda r: (r["sentence"], r["run"])
    by_a = {key(r): r for r in a}
    print("\nDifferent verdicts (A -> B):")
    n = 0
    for r in b:
        o = by_a.get(key(r))
        if o and o["verdict"] != r["verdict"]:
            n += 1
            print(f"  run {r['run']}: {o['verdict']} -> {r['verdict']}: {r['sentence']}")
            print(f"      A: {o['answer']!r} = {o['result']!r}")
            print(f"      B: {r.get('form', r['answer'])} -> {r['line']!r} = {r['result']!r} {r['why']}")
    print(f"  {n} of {len(b)}")
    why = collections.Counter(r["why"].split(":")[0] for r in b if r["why"])
    print("\nReasons in B:", dict(why))


main()
