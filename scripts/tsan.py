"""Run separate ThreadSanitizer builds without hiding races or unexplained failures."""
import json
from pathlib import Path
import subprocess

directory = Path('build/tsan')
directory.mkdir(parents=True, exist_ok=True)
flags = '-std=c17 -O1 -g -Wall -Wextra -Wpedantic -Werror -fno-omit-frame-pointer -fsanitize=thread'
log = []


def record(status, stage, reason=''):
    (directory / 'result.json').write_text(json.dumps(
        {'status': status, 'stage': stage, 'reason': reason}, indent=2) + '\n')
    (directory / 'output.txt').write_text('\n'.join(log))
    print('ThreadSanitizer:', status, stage, reason, flush=True)


def execute(arguments, stage, timeout=180):
    result = subprocess.run(arguments, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=timeout)
    log.append('$ ' + ' '.join(arguments) + '\n' + result.stdout)
    print(result.stdout, end='', flush=True)
    if result.returncode:
        # This precise startup failure occurs on some ASLR/runtime combinations.
        # Any diagnostic identifying an actual race must still fail the build.
        incompatible = 'FATAL: ThreadSanitizer: unexpected memory mapping' in result.stdout
        race = 'WARNING: ThreadSanitizer:' in result.stdout or 'data race' in result.stdout
        if incompatible and not race:
            record('unsupported', stage, 'ThreadSanitizer runtime rejected the process memory mapping')
            raise SystemExit(0)
        record('fail', stage, 'nonzero exit ' + str(result.returncode))
        raise SystemExit(result.returncode if result.returncode > 0 else 1)


execute(['clang', *flags.split(), '-pthread', 'scripts/tsan_probe.c',
         '-o', str(directory / 'probe')], 'probe build')
execute([str(directory / 'probe')], 'runtime probe', 30)
execute(['make', 'CC=clang', 'BUILD=build/tsan', 'CFLAGS=' + flags,
         'LDFLAGS=-fsanitize=thread', 'test'], 'full suite')
record('pass', 'full suite')
