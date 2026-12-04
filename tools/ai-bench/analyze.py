"""Why the models miss, and what combinations of models would reach.

    python3 -I tools/ai-bench/analyze.py FILE.jsonl [FILE.jsonl ...] [--per-month N]

Reads calc --ai-bench (or --ai-rejudge) results. No request goes out: the
combinations are worked out from the answers already measured, sentence by
sentence and run by run (run 1 of model A with run 1 of model B).

1. Per model, every calculation without a hit, sorted by cause:
   spelling   the right idea in a form calc does not take: the right number
              without the unit asked for or with an extra one, calc asks
              back, or calc cannot read the answer ("calc: ...").
   approach   a check refused it: a number of its own, "/ 1 year",
              a percent divided twice, a digit glued to a placeholder.
   placeholder a placeholder lost or invented.
   meaning    a wrong result, or the model saw no calculation.
   provider   the request failed.

2. Combinations of two models:
   fallback   ask A; only when A gives no number, ask B.
   agree      ask both at once; show a number only when both give the same.
   by-lang    German sentences to A, English to B.

A "number shown" is hit, wrong, number-only or extra-unit (that is what
the notepad would show). Rates are over the calculations; "no-calc wrong"
counts results shown for lines that are no calculation.
"""
import itertools
import json
import statistics
import sys
from collections import defaultdict

SHOWN = {"hit", "wrong", "number-only", "extra-unit"}


def cause(r):
    v, why = r["verdict"], r.get("why", "") or ""
    if v in ("number-only", "extra-unit", "question"):
        return "spelling"
    if v == "fault":
        return "provider"
    if v == "wrong":
        return "meaning"
    if v == "declined":
        if why.startswith("calc:"):
            return "spelling"
        if "placeholder" in why and "glued" not in why:
            return "placeholder"
        if why:
            return "approach"
        return "meaning"  # the model saw no calculation
    return "other"


def load(paths):
    rows = []
    for p in paths:
        with open(p) as lines:
            rows += [json.loads(l) for l in lines if l.strip()]
    return rows


def main():
    args = sys.argv[1:]
    per_month = 100
    if "--per-month" in args:
        i = args.index("--per-month")
        per_month = int(args[i + 1])
        del args[i:i + 2]
    rows = load(args)
    by = defaultdict(dict)  # model -> (run, sentence) -> row
    for r in rows:
        by[r["model"]][(r["run"], r["sentence"])] = r
    models = sorted(by)

    print("## 1. Why calculations miss (both runs)\n")
    print("hit % counts failed requests as misses; \"hit % w/o faults\" leaves them out (as summarize.py).\n")
    print("| model | calcs | hit % | hit % w/o faults | wrong % | spelling | approach | placeholder | meaning | provider |")
    print("|---|---|---|---|---|---|---|---|---|---|")
    for m in models:
        calc = [r for r in by[m].values() if r["expected"]]
        miss = defaultdict(int)
        for r in calc:
            if r["verdict"] != "hit":
                miss[cause(r)] += 1
        n = len(calc)
        hit = sum(r["verdict"] == "hit" for r in calc)
        wrong = sum(r["verdict"] == "wrong" for r in calc)
        nf = n - miss["provider"]
        print(f"| {m} | {n} | {100*hit/n:.1f} | {100*hit/max(1,nf):.1f} | {100*wrong/n:.1f} | {miss['spelling']} | {miss['approach']} | "
              f"{miss['placeholder']} | {miss['meaning']} | {miss['provider']} |")

    print("\n## 2. Single models and combinations\n")
    print(f"Cost per month at {per_month} questions; time is the median of what the user waits for.\n")
    print("| strategy | hit % | wrong % | no number % | no-calc wrong | median s | p90 s | $ per 1000 | $ per month |")
    print("|---|---|---|---|---|---|---|---|---|")
    results = []

    def report(name, outcomes):
        # outcomes: list of (expected?, verdict, ms, cost)
        calc = [o for o in outcomes if o[0]]
        nocalc = [o for o in outcomes if not o[0]]
        n = len(calc)
        hit = 100 * sum(o[1] == "hit" for o in calc) / n
        wrong = 100 * sum(o[1] == "wrong" for o in calc) / n
        none = 100 * sum(o[1] not in SHOWN for o in calc) / n
        ncw = sum(o[1] in SHOWN for o in nocalc)
        ms = sorted(o[2] for o in outcomes)
        cost = sum(o[3] for o in outcomes) / len(outcomes)
        results.append((hit, -wrong, name))
        print(f"| {name} | {hit:.1f} | {wrong:.1f} | {none:.1f} | {ncw}/{len(nocalc)} | {statistics.median(ms)/1000:.2f} | "
              f"{ms[int(0.9*(len(ms)-1))]/1000:.2f} | {1000*cost:.3f} | {per_month*cost:.3f} |")

    def c(r):
        return r["cost"] if r.get("cost") and r["cost"] > 0 else 0.0

    for m in models:
        report(m, [(bool(r["expected"]), r["verdict"], r["ms"], c(r)) for r in by[m].values()])
    for a, b in itertools.permutations(models, 2):
        keys = sorted(set(by[a]) & set(by[b]))
        if not keys:
            continue
        fb, ag, bl = [], [], []
        for k in keys:
            ra, rb = by[a][k], by[b][k]
            exp = bool(ra["expected"])
            if ra["verdict"] in SHOWN:
                fb.append((exp, ra["verdict"], ra["ms"], c(ra)))
            else:
                fb.append((exp, rb["verdict"], ra["ms"] + rb["ms"], c(ra) + c(rb)))
            if a < b:
                same = ra["verdict"] in SHOWN and rb["verdict"] in SHOWN and ra["result"] == rb["result"]
                ag.append((exp, ra["verdict"] if same else "declined", max(ra["ms"], rb["ms"]), c(ra) + c(rb)))
            r = ra if ra["lang"] == "de" else rb
            bl.append((exp, r["verdict"], r["ms"], c(r)))
        report(f"fallback: {a} → {b}", fb)
        if ag:
            report(f"agree: {a} + {b}", ag)
        report(f"by-lang: de {a}, en {b}", bl)

    print("\n## 3. Best by hit rate (then fewest wrong)\n")
    for hit, negwrong, name in sorted(results, reverse=True)[:12]:
        print(f"- {hit:.1f} % hit, {-negwrong:.1f} % wrong: {name}")


if __name__ == "__main__":
    main()
