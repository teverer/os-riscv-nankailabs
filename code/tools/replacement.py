"""Lab9 Challenge 1 (2412352): compare actual QEMU evictions to a reference model."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


def reference(policy, trace):
    queue, hot, victims = [], set(), []
    for page in trace:
        if page in queue:
            if policy == "lru":
                queue.remove(page)
                queue.append(page)
        else:
            if len(queue) == 4:
                while policy == "clock" and queue[0] in hot:
                    hot.remove(queue[0])
                    queue.append(queue.pop(0))
                victims.append(queue.pop(0))
            queue.append(page)
        hot.add(page)
    return victims


def run(cwd, *args):
    try:
        result = subprocess.run(["make", "-s", *args], cwd=cwd, timeout=60,
                                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, check=True)
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired) as exc:
        print(str(exc.stdout)[-1600:])
        raise SystemExit(f"Failed to run make {' '.join(args)}") from exc
    return result.stdout


def main():
    root = Path(__file__).resolve().parents[1]
    print("Building isolated QEMU test (4 frames, 5 pages)...")
    with tempfile.TemporaryDirectory(prefix="lab9-lru-") as tmp:
        work = Path(tmp) / "code"
        shutil.copytree(root, work, ignore=shutil.ignore_patterns("bin", "obj", "disk0"))
        run(work, "-j4", "DEFS=-DLAB9_CHALLENGE1")
        print("Running kernel checks...")
        log = run(work, "DEFS=-DLAB9_CHALLENGE1", "qemu")

    marker = "Clock/LRU isolation and empty queue: PASS"
    if marker not in log or "Replacement checks complete" not in log:
        raise SystemExit(log[-1400:])
    print(marker)
    tests = re.findall(r"BEGIN policy (\w+) swap manager(.*?)END faults=(\d+)", log, re.S)
    if [case[0] for case in tests] != ["fifo", "clock", "lru"]:
        raise SystemExit("Missing replacement results")
    trace = re.search(r"Trace: ([1-5]+)", log).group(1)
    print("Trace:", " ".join(trace))
    for policy, output, faults in tests:
        victims = [str(int(va, 16) // 4096) for va in
                   re.findall(r"store page in vaddr 0x([0-9a-f]+)", output)]
        expected = reference(policy, trace)
        if (f"Trace: {trace}" not in output or victims != expected
                or int(faults) != 4 + len(expected)):
            raise SystemExit(f"{policy}: expected {expected}, got {victims}, faults={faults}")
        print(f"{policy.upper():5}  faults={int(faults):2}  victims={' '.join(victims)}  PASS")


if __name__ == "__main__":
    main()
