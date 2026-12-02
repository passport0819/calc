"""Summarises calc --ai-bench results (JSON lines) per model.

hit: same result as the expected calculation. wrong: a result, but a
different one (or a result for a line that is no calculation) - the worst
case. declined: no result for a calculation. ask: calc asks back (as with
the typed line). nounit: the right number without the unit asked for. xunit: the right number with an
odd extra unit ("2.7 €/kg", "475 h·€"). fault: the request failed.
"""
import json
import os
import statistics
import sys
from collections import defaultdict

with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "providers.json")) as providers_file:
    allowed = {p["name"] for p in json.load(providers_file)["allow"]}
# A developer's tool run by hand: it reads the results file named on its
# command line, with the rights of whoever runs it; there is no request and
# no other user (SonarQube pythonsecurity:S8707 is a false alarm here).
with open(sys.argv[1]) as lines:  # NOSONAR
    rows = [json.loads(l) for l in lines if l.strip()]
by = defaultdict(list)
for r in rows:
    by[r["model"]].append(r)

head = f"{'model':42} {'calc':>5} {'hit%':>6} {'wrong%':>7} {'decl%':>6} {'ask%':>5} {'nounit%':>7} {'xunit%':>6} {'de hit%':>7} {'en hit%':>7} {'no-calc ok':>10} {'fault':>5} {'med ms':>7} {'p90 ms':>7} {'$ total':>9} {'$/1000':>7}"
print(head)
print("-" * len(head))
total = 0.0
for model, rs in by.items():
    calc = [r for r in rs if r["expected"]]
    nocalc = [r for r in rs if not r["expected"]]
    ok = [r for r in rs if r["verdict"] != "fault"]
    def pct(xs, v):
        xs = [x for x in xs if x["verdict"] != "fault"]
        return 100 * sum(x["verdict"] == v for x in xs) / len(xs) if xs else float("nan")
    ms = sorted(r["ms"] for r in ok) or [0]
    cost = sum(r["cost"] for r in rs if r["cost"] and r["cost"] > 0)
    total += cost
    p90 = ms[min(len(ms) - 1, int(0.9 * len(ms)))]
    print(f"{model:42} {len(calc):5} {pct(calc,'hit'):6.1f} {pct(calc,'wrong'):7.1f} {pct(calc,'declined'):6.1f} {pct(calc,'question'):5.1f} {pct(calc,'number-only'):7.1f} {pct(calc,'extra-unit'):6.1f} "
          f"{pct([r for r in calc if r['lang']=='de'],'hit'):7.1f} {pct([r for r in calc if r['lang']=='en'],'hit'):7.1f} "
          f"{sum(r['verdict']=='correct-decline' for r in nocalc):4}/{len(nocalc):<5} {sum(r['verdict']=='fault' for r in rs):5} "
          f"{statistics.median(ms):7.0f} {p90:7.0f} {cost:9.4f} {1000*cost/max(1,len(rs)):7.3f}")
    providers = defaultdict(int)
    for r in rs:
        providers[r["provider"] or "-"] += 1
    print(f"{'':42} providers: " + ", ".join(f"{k} {v}" for k, v in sorted(providers.items())))
    faults = defaultdict(int)
    for r in rs:
        if r["verdict"] == "fault":
            faults[r["why"]] += 1
    if faults:
        print(f"{'':42} faults: " + ", ".join(f"{k} ({v})" for k, v in faults.items()))
bad = sorted({r["provider"] for r in rows if r["provider"] and r["provider"] not in allowed})
print("\nproviders outside the allowed list: " + (", ".join(bad) if bad else "none"))
print(f"\ntotal cost: {total:.4f} USD over {len(rows)} requests")
