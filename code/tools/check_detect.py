"""Run the four lock scenarios in separate QEMU instances."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def run(tree, name):
    end = "handoff pass" if name == "handoff" else "K> "
    cmd = ["qemu-system-riscv64", "-machine", "virt", "-nographic", "-bios",
           "default", "-device", "loader,file=bin/ucore.img,addr=0x80200000"]
    with (tree / "console.log").open("wb") as log, subprocess.Popen(
            cmd, cwd=tree, stdin=subprocess.DEVNULL, stdout=log,
            stderr=subprocess.STDOUT) as qemu:
        try:
            deadline = time.monotonic() + 15
            while True:
                out = (tree / "console.log").read_text(errors="replace")
                if end in out or qemu.poll() is not None or time.monotonic() > deadline:
                    break
                time.sleep(.05)
        finally:
            qemu.kill()
    if f"[detect] {name}" not in out or end not in out or "kernel panic" in out:
        raise RuntimeError(out[-1500:])
    for line in out.splitlines():
        if line.startswith(("[detect]", "[wait]", "K>")):
            print(line)
    print(f"{name}: PASS", flush=True)


with tempfile.TemporaryDirectory(prefix="lab7-lock-") as tmp:
    tree = Path(tmp) / "code"
    shutil.copytree(ROOT, tree, ignore=shutil.ignore_patterns("obj", "bin", ".git"))
    for case, name in enumerate(("handoff", "deadlock", "reentry", "overlap"), 1):
        print("Testing", name, flush=True)
        (tree / "kern/sync/check_detect.c").touch()
        build = subprocess.run(["make", "-j4", f"DEFS=-DCHECK_LOCKS -DCHECK_CASE={case}"],
                       cwd=tree, capture_output=True, text=True)
        if build.returncode:
            raise RuntimeError(build.stderr)
        run(tree, name)
