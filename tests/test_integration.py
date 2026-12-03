"""Exercise the actual scheduler executable with bounded synthetic manifests."""
from __future__ import annotations

import os
from pathlib import Path
import random
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
BINARY = Path(os.environ.get("JOBS_BIN", ROOT / "build" / "job-scheduler")).resolve()


def xor_through(amount: int) -> int:
    return (amount, 1, amount + 1, 0)[amount % 4]


class SchedulerCLI(unittest.TestCase):
    def setUp(self) -> None:
        self.scratch = tempfile.TemporaryDirectory(prefix="p100-jobs-")
        self.addCleanup(self.scratch.cleanup)
        self.cwd = Path(self.scratch.name).resolve()

    def invoke(self, manifest: bytes | str = b"", *, workers: int = 2,
               capacity: int = 16, args: list[str] | None = None) -> subprocess.CompletedProcess[bytes]:
        if isinstance(manifest, str):
            manifest = manifest.encode("ascii")
        return subprocess.run(
            [str(BINARY), *(args if args is not None else ["-", str(workers), str(capacity)])],
            input=manifest, cwd=self.cwd, capture_output=True, timeout=8, check=False,
        )

    def rows(self, process: subprocess.CompletedProcess[bytes]) -> list[dict[str, str]]:
        self.assertEqual(process.returncode, 0, process.stderr)
        self.assertEqual(process.stderr, b"")
        lines = process.stdout.decode("ascii").splitlines()
        self.assertTrue(lines[0].startswith("SCHEDULER\t"), lines)
        self.assertTrue(lines[-1].startswith("SUMMARY\t"), lines)
        results = []
        for line in lines[1:-1]:
            fields = line.split("\t")
            self.assertEqual(fields[0], "JOB")
            self.assertEqual(len(fields), 8)
            result = dict(field.split("=", 1) for field in fields[2:])
            result["id"] = fields[1]
            results.append(result)
        summary = dict(field.split("=", 1) for field in lines[-1].split("\t")[1:])
        self.assertEqual(int(summary["accepted"]), len(results))
        self.assertEqual(int(summary["succeeded"]), sum(row["state"] == "SUCCEEDED" for row in results))
        self.assertEqual(int(summary["failed"]), sum(row["state"] == "FAILED" for row in results))
        return results

    def verify_jobs(self, process: subprocess.CompletedProcess[bytes],
                    specs: list[tuple[str, int, str, int]]) -> list[dict[str, str]]:
        rows = self.rows(process)
        self.assertEqual([row["id"] for row in rows], [spec[0] for spec in specs])
        dispatch = sorted(range(len(specs)), key=lambda index: (-specs[index][1], index))
        ordinal = {index: rank + 1 for rank, index in enumerate(dispatch)}
        for index, ((identifier, priority, operation, amount), row) in enumerate(zip(specs, rows)):
            expected = amount * (amount + 1) // 2 if operation == "SUM" else xor_through(amount)
            if operation == "FAIL":
                expected = 0
            self.assertEqual(row, {
                "id": identifier, "priority": str(priority), "op": operation,
                "state": "FAILED" if operation == "FAIL" else "SUCCEEDED",
                "value": str(expected), "dispatch": str(ordinal[index]),
                "error": "1" if operation == "FAIL" else "0",
            })
        return rows

    @staticmethod
    def manifest(specs: list[tuple[str, int, str, int]]) -> str:
        return "".join(f"{name} {priority} {operation} {amount}\n" for name, priority, operation, amount in specs)

    def test_priority_fifo_results_remain_in_input_order(self) -> None:
        specs = [("low", 1, "SUM", 10), ("high", 9, "XOR", 7),
                 ("failure", 5, "FAIL", 0), ("fifo", 9, "SUM", 5)]
        self.verify_jobs(self.invoke(self.manifest(specs), capacity=4), specs)

    def test_equal_priority_fifo_with_eight_workers(self) -> None:
        specs = [(f"job{i}", 4, "SUM", i) for i in range(64)]
        self.verify_jobs(self.invoke(self.manifest(specs), workers=8, capacity=64), specs)

    def test_worker_count_does_not_change_reported_job_results(self) -> None:
        specs = [(f"job{i}", (i * 7) % 10, "XOR", i * 43) for i in range(40)]
        serial = self.verify_jobs(self.invoke(self.manifest(specs), workers=1, capacity=40), specs)
        parallel = self.verify_jobs(self.invoke(self.manifest(specs), workers=8, capacity=40), specs)
        self.assertEqual(serial, parallel)

    def test_zero_and_maximum_operations(self) -> None:
        specs = [("sumzero", 0, "SUM", 0), ("xorzero", 0, "XOR", 0),
                 ("summax", 9, "SUM", 1_000_000), ("xormax", 9, "XOR", 1_000_000)]
        self.verify_jobs(self.invoke(self.manifest(specs)), specs)

    def test_empty_and_whitespace_only_manifests(self) -> None:
        for manifest in (b"", b"\n \t\r\n"):
            with self.subTest(manifest=manifest):
                self.assertEqual(self.rows(self.invoke(manifest)), [])

    def test_named_manifest_and_owned_scratch_are_unchanged(self) -> None:
        manifest = self.cwd / "synthetic.jobs"
        manifest.write_text("a 3 SUM 8\nb 2 FAIL 0\n", encoding="ascii")
        sentinel = self.cwd / "sentinel.bin"
        sentinel.write_bytes(b"owned fixture\x00\xff")
        before = {path.name: (path.stat().st_mode, path.stat().st_mtime_ns, path.read_bytes())
                  for path in self.cwd.iterdir()}
        self.verify_jobs(self.invoke(args=[str(manifest), "2", "2"]),
                         [("a", 3, "SUM", 8), ("b", 2, "FAIL", 0)])
        after = {path.name: (path.stat().st_mode, path.stat().st_mtime_ns, path.read_bytes())
                 for path in self.cwd.iterdir()}
        self.assertEqual(before, after)

    def test_duplicate_ids_reject_entire_manifest(self) -> None:
        process = self.invoke("same 1 SUM 1\nsame 9 XOR 2\n")
        self.assertEqual(process.returncode, 2)
        self.assertEqual(process.stdout, b"")
        self.assertIn(b"INVALID", process.stderr)

    def test_strict_fields_allowlist_and_numeric_bounds(self) -> None:
        invalid = ["a 1 SUM", "a 1 SUM 1 extra", "a 1 EXEC 0", "a 1 sum 0", "a 1 FAIL 1",
                   "a 10 SUM 1", "a -1 SUM 1", "a +1 SUM 1", "a 1 SUM -1", "a 1 SUM +1",
                   "a 1 SUM 1000001", "a 1 SUM 18446744073709551616", "a 1 XOR 0.1",
                   "bad.name 1 SUM 1", "0123456789abcdefg 1 SUM 1", "a 1 SUM 1;echo"]
        for line in invalid:
            with self.subTest(line=line):
                process = self.invoke("valid 0 SUM 1\n" + line + "\n")
                self.assertEqual(process.returncode, 2, process.stderr)
                self.assertEqual(process.stdout, b"")
                self.assertIn(b"INVALID", process.stderr)

    def test_whitespace_and_final_line_without_newline(self) -> None:
        specs = [("abcdefghijklmnop", 9, "SUM", 4), ("_0-", 0, "XOR", 5)]
        self.verify_jobs(self.invoke(" \tabcdefghijklmnop\t9\tSUM\t4\r\n_0- 0 XOR 5"), specs)

    def test_queue_capacity_rejects_before_execution(self) -> None:
        process = self.invoke("a 0 SUM 1\nb 9 XOR 1\n", workers=8, capacity=1)
        self.assertEqual(process.returncode, 1)
        self.assertEqual(process.stdout, b"")
        self.assertIn(b"FULL", process.stderr)

    def test_total_job_limit(self) -> None:
        specs = [(f"job{i}", i % 10, "XOR", i) for i in range(256)]
        self.verify_jobs(self.invoke(self.manifest(specs), workers=8, capacity=256), specs)
        process = self.invoke(self.manifest(specs) + "extra 0 SUM 0\n", workers=8, capacity=256)
        self.assertEqual(process.returncode, 1)
        self.assertEqual(process.stdout, b"")
        self.assertIn(b"LIMIT", process.stderr)

    def test_line_and_manifest_lifetime_bounds(self) -> None:
        exact = "a 0 SUM 0" + " " * (128 - len("a 0 SUM 0"))
        self.verify_jobs(self.invoke(exact + "\n"), [("a", 0, "SUM", 0)])
        oversized = self.invoke(exact + " \n")
        self.assertEqual(oversized.returncode, 2)
        self.assertEqual(oversized.stdout, b"")
        self.assertEqual(self.rows(self.invoke(b"\n" * 512)), [])
        excess = self.invoke(b"\n" * 513)
        self.assertEqual(excess.returncode, 1)
        self.assertEqual(excess.stdout, b"")
        self.assertIn(b"LIMIT", excess.stderr)

    def test_invalid_unterminated_input_exits_without_waiting_for_eof(self) -> None:
        for payload in (b"x" * 129, b"a 0 SUM 0\x00", b"a 0 SUM 0\x01"):
            with self.subTest(payload=payload[:20]):
                process = subprocess.Popen([str(BINARY), "-", "1", "1"], cwd=self.cwd,
                                           stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                try:
                    assert process.stdin is not None
                    process.stdin.write(payload)
                    process.stdin.flush()
                    self.assertEqual(process.wait(timeout=3), 2)
                    assert process.stdout is not None and process.stderr is not None
                    self.assertEqual(process.stdout.read(), b"")
                    self.assertIn(b"INVALID", process.stderr.read())
                finally:
                    if process.poll() is None:
                        process.kill()
                    process.wait(timeout=3)
                    for stream in (process.stdin, process.stdout, process.stderr):
                        if stream is not None:
                            stream.close()

    def test_named_directory_symlink_fifo_and_missing_file_reject_promptly(self) -> None:
        regular = self.cwd / "regular.jobs"
        regular.write_text("a 0 SUM 0\n", encoding="ascii")
        directory = self.cwd / "directory"
        directory.mkdir()
        link = self.cwd / "link.jobs"
        link.symlink_to(regular)
        fifo = self.cwd / "fifo.jobs"
        os.mkfifo(fifo)
        for path in (directory, link, fifo, self.cwd / "missing.jobs"):
            with self.subTest(path=path.name):
                process = self.invoke(args=[str(path), "1", "1"])
                self.assertEqual(process.returncode, 1, process.stderr)
                self.assertEqual(process.stdout, b"")

    def test_invalid_configuration_and_argument_count(self) -> None:
        for args in ([], ["-"], ["-", "1"], ["-", "1", "1", "extra"],
                     ["-", "0", "1"], ["-", "9", "1"], ["-", "1", "0"], ["-", "1", "257"],
                     ["-", "+1", "1"], ["-", "1", "-1"], ["-", "1.0", "1"],
                     ["--cancel"], ["--help", "extra"]):
            with self.subTest(args=args):
                process = self.invoke(args=args)
                self.assertEqual(process.returncode, 2)
                self.assertEqual(process.stdout, b"")

    def test_help_and_synthetic_demo(self) -> None:
        help_result = self.invoke(args=["--help"])
        self.assertEqual(help_result.returncode, 0)
        self.assertIn(b"job-scheduler", help_result.stdout)
        self.assertEqual(help_result.stderr, b"")
        specs = [("low", 1, "SUM", 10), ("high", 9, "XOR", 7),
                 ("fail", 5, "FAIL", 0), ("fifo", 9, "SUM", 5)]
        self.verify_jobs(self.invoke(args=["--demo"]), specs)

    def test_seeded_manifest_repetitions(self) -> None:
        random_source = random.Random(48_100)
        for repeat in range(9):
            specs = []
            for index in range(40):
                operation = random_source.choice(["SUM", "XOR", "FAIL"])
                amount = 0 if operation == "FAIL" else random_source.randrange(1001)
                specs.append((f"job{index}", random_source.randrange(10), operation, amount))
            with self.subTest(repeat=repeat):
                self.verify_jobs(self.invoke(self.manifest(specs), workers=(1, 2, 8)[repeat % 3], capacity=40), specs)


if __name__ == "__main__":
    unittest.main()
