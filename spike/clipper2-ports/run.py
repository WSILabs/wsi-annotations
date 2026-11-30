"""Run every harness: correctness cases in parallel, then benchmarks one at a time.

    python run.py                 # all harnesses, cases and benchmarks
    python run.py --cases-only    # skip the benchmarks
    python run.py go clipper2-rs  # just these

Harnesses (from build.cmd): cpp-<version> for each C++ version in data/, go, and the Rust
options clipper2-rust, clipper2-rs, clipper2 and i_overlay. Results go to
out/results_<name>.txt (cases) and out/bench_<name>.txt (benchmarks).
"""

import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
BIN, OUT = HERE / "bin", HERE / "out"
RUST_PORTS = ["clipper2-rust", "clipper2-rs", "clipper2", "i_overlay"]


def harnesses():
    found = {}
    for exe in sorted(BIN.glob("harness_cpp-*.exe")):
        found["cpp-" + exe.stem[len("harness_cpp-"):]] = [str(exe)]
    if (BIN / "harness_go.exe").exists():
        found["go"] = [str(BIN / "harness_go.exe")]
    if (BIN / "harness_rust.exe").exists():
        for port in RUST_PORTS:
            found[port] = [str(BIN / "harness_rust.exe"), port]
    return found


def run(name, cmd, cases, out):
    t0 = time.time()
    r = subprocess.run(cmd + [str(cases), str(out)], capture_output=True, text=True)
    status = "ok" if r.returncode == 0 else f"FAILED ({r.returncode}): {r.stderr.strip()[-300:]}"
    return f"{name:<14} {cases.name:<10} {time.time() - t0:7.1f} s  {status}"


def main(argv):
    cases_only = "--cases-only" in argv
    wanted = [a for a in argv if not a.startswith("--")]
    all_h = harnesses()
    chosen = {n: c for n, c in all_h.items() if not wanted or n in wanted}
    if not chosen:
        sys.exit(f"no harnesses; built: {', '.join(all_h) or 'none (run build.cmd)'}")
    with ThreadPoolExecutor(max_workers=4) as pool:
        for line in pool.map(lambda nc: run(nc[0], nc[1], OUT / "cases.txt", OUT / f"results_{nc[0]}.txt"),
                             chosen.items()):
            print(line, flush=True)
    if not cases_only:
        for name, cmd in chosen.items():
            print(run(name, cmd, OUT / "bench.txt", OUT / f"bench_{name}.txt"), flush=True)


if __name__ == "__main__":
    main(sys.argv[1:])
