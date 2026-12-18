"""Lab9 Challenge 2 2412195: run mapshare and require the kernel cleanup check."""
from pathlib import Path
import shutil
import subprocess
import tempfile
from replacement import run

with tempfile.TemporaryDirectory(prefix="lab9-map-") as tmp:
    work = Path(tmp) / "code"
    shutil.copytree(Path(__file__).resolve().parents[1], work,
                    ignore=shutil.ignore_patterns("bin", "obj", "disk0"))
    print("Building isolated mapshare kernel...")
    run(work, "-j4", "DEFS=-DTEST=mapshare -DCHECK_MAPPINGS")
    print("Running shared mapping and COW tests in QEMU...")
    cmd = ["qemu-system-riscv64", "-machine", "virt", "-nographic", "-bios",
           "default", "-device", "loader,file=bin/ucore.img,addr=0x80200000"]
    try:
        result = subprocess.run(cmd, cwd=work, stdin=subprocess.DEVNULL, timeout=20,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    except subprocess.TimeoutExpired as exc:
        raise SystemExit("QEMU timeout\n" + (exc.stdout or b"").decode(errors="replace")[-1500:])
    log = result.stdout
    lines = [line for line in log.splitlines() if line.startswith("[mmap]")]
    if (result.returncode or "panic" in log or "writeback failed" in log
            or len(lines) != 6 or not all(line.endswith("PASS") for line in lines)
            or "cache empty" not in lines[-1]):
        raise SystemExit(log[-1500:])
    print(*lines, sep="\n")
