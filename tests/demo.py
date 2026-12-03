"""Capture only the actual executable's deterministic synthetic demonstration."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
binary = Path(os.environ.get("JOBS_BIN", root / "build" / "job-scheduler")).resolve()
with tempfile.TemporaryDirectory(prefix="p100-jobs-demo-") as scratch:
    result = subprocess.run([str(binary), "--demo"], cwd=Path(scratch).resolve(),
                            capture_output=True, text=True, timeout=8, check=True)
    if result.stderr:
        raise SystemExit(result.stderr)
    print(result.stdout, end="")
