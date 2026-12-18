#!/usr/bin/env python3
"""Build and compare three Lab6 policies in isolated, single-CPU QEMU runs."""
# lab6 challenge1 2412195
import re
import shutil
import subprocess
import tempfile
from pathlib import Path
from statistics import mean


ROOT = Path(__file__).resolve().parents[1]
WORKLOADS = ((5, 3, 1), (1, 3, 5), (3, 3, 3))


def run_policy(tree, policy):
    print(f"[{policy}] Building schedbench...", flush=True)
    subprocess.run(["make", "clean"], cwd=tree, check=True)
    flags = f"DEFS=-DSCHED_BENCH -DSCHED_{policy}"
    subprocess.run(["make", "-j4", "build-schedbench", flags], cwd=tree, check=True)
    # timeout creates a separate process group. Keep QEMU -nographic from
    # accessing the controlling terminal and being stopped by job control.
    print(f"[{policy}] Starting QEMU...", flush=True)
    lines = []
    with subprocess.Popen(["timeout", "90", "make", "qemu"], cwd=tree,
                          stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True) as result:
        for line in result.stdout:
            lines.append(line)
            if line.startswith("batch="):
                print(f"[{policy}] {line.strip()}", flush=True)
    output = "".join(lines)
    if result.returncode == 124:
        raise RuntimeError(f"{policy} QEMU timed out after 90s:\n{output[-2000:]}")
    for marker in (f"sched class: {policy}_scheduler", "schedbench pass.",
                   "init check memory pass."):
        if result.returncode or marker not in output:
            raise RuntimeError(f"{policy} run failed:\n{output[-2000:]}")
    return output


def measure(policy, output):
    groups = {}
    for line in output.splitlines():
        header = re.fullmatch(r"batch=(\d+) round=(\d+)", line)
        if header:
            key = tuple(map(int, header.groups()))
            groups[key] = []
        elif line.startswith("job "):
            job = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", line)}
            groups[key].append(job)
            print(policy, *key, line)

    for batch, work in enumerate(WORKLOADS):
        rows = []
        for trial in range(1, 4):
            jobs = groups[batch, trial]
            # No PID wrap in 27 forks. PID order gives the original arrival order.
            arrival = sorted(jobs, key=lambda j: j["pid"])
            if tuple(j["work"] for j in arrival) != work:
                raise ValueError(f"Incorrect workload: {jobs}")
            if policy != "RR":
                expected = sorted(arrival, key=lambda j: j["work"]) if policy == "SJF" else arrival
                if jobs != expected or any(j["switches"] != 1 for j in jobs):
                    raise ValueError(f"{policy} order or preemption error: {jobs}")
            elif not any(j["switches"] > 1 for j in jobs):
                raise ValueError(f"RR did not rotate: {jobs}")
            for j in jobs:
                response = j["S"] - j["A"]
                turnaround = j["F"] - j["A"]
                wait = turnaround - j["T"]
                if not 0 <= response <= wait < turnaround:
                    raise ValueError(f"Inconsistent timestamps: {j}")
                rows.append((response, turnaround, wait, j["switches"]))
        yield policy, work, tuple(map(mean, zip(*rows)))


def main():
    results = []
    with tempfile.TemporaryDirectory(prefix="lab6-bench-") as tmp:
        tree = Path(tmp)
        for folder in ("kern", "libs", "user", "tools"):
            shutil.copytree(ROOT / folder, tree / folder)
        shutil.copy(ROOT / "Makefile", tree)
        for policy in ("RR", "FIFO", "SJF"):
            results.extend(measure(policy, run_policy(tree, policy)))
    print("\nPer-job means over 3 trials (time in 10 ms ticks)")
    print("policy  work       response  turnaround  wait     switch-ins")
    for policy, work, (response, turnaround, wait, switches) in results:
        print(f"{policy:6}  {work}  {response:8.2f}  {turnaround:10.2f}  "
              f"{wait:7.2f}  {switches:10.2f}")


if __name__ == "__main__":
    main()
