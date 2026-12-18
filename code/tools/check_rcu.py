"""Run the single-CPU RCU self-test in an isolated build."""
from pathlib import Path
import shutil
import subprocess
import tempfile

with tempfile.TemporaryDirectory(prefix="lab7-rcu-") as tmp:
    tree = Path(tmp) / "code"
    shutil.copytree(Path(__file__).resolve().parents[1], tree,
                    ignore=shutil.ignore_patterns("bin", "obj"))
    print("Building RCU test kernel...")
    build = subprocess.run(["make", "-s", "-j4", "DEFS=-DCHECK_RCU"], cwd=tree,
                           capture_output=True, text=True)
    if build.returncode:
        raise SystemExit(build.stderr)
    print("Running RCU tests in QEMU...")
    cmd = ["qemu-system-riscv64", "-machine", "virt", "-nographic", "-bios",
           "default", "-device", "loader,file=bin/ucore.img,addr=0x80200000"]
    try:
        run = subprocess.run(cmd, cwd=tree, stdin=subprocess.DEVNULL, timeout=15,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    except subprocess.TimeoutExpired as e:
        raise SystemExit("QEMU timeout\n" + (e.stdout or b"").decode(errors="replace")[-1400:])
    lines = [line for line in run.stdout.splitlines() if line.startswith("[rcu]")]
    if (run.returncode or "kernel panic" in run.stdout or len(lines) != 4
            or not all(line.endswith("PASS") for line in lines)):
        raise SystemExit(run.stdout[-1400:])
    print(*lines, sep="\n")
