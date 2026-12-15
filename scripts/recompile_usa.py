"""Recompile the USA disc with its verified player 0 profile-load hook.

The shared config is the source for both PAL translations. Keep this hook
separate until its counterparts have been checked on those discs.
"""
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime/region'))
from hook_addresses import USA_XEX_SHA256


def main():
    xex = ROOT / 'game/files/default.xex'
    if not xex.is_file() or hashlib.sha256(xex.read_bytes()).hexdigest() != USA_XEX_SHA256:
        sys.exit(f'{xex}: expected the USA TU1 executable (SHA-256 {USA_XEX_SHA256})')

    tools = ROOT / 'tools/XenonRecomp'
    exe = tools / 'build/XenonRecomp' / ('XenonRecomp.exe' if os.name == 'nt' else 'XenonRecomp')
    config = ROOT / 'config'
    out = ROOT / 'ppc'
    out.mkdir(exist_ok=True)
    # XenonRecomp resolves the input, output and switch tables relative to the config.
    tmp = tempfile.NamedTemporaryFile(dir=config, suffix='.toml', delete=False)
    try:
        with tmp:
            tmp.write((config / 'nfsmw.toml').read_bytes() + b'\n')
            tmp.write((config / 'achievements-usa.toml').read_bytes())
        subprocess.run([exe, tmp.name, tools / 'XenonUtils/ppc_context.h'], cwd=ROOT, check=True)
    finally:
        Path(tmp.name).unlink()
    call = re.compile(rb'^[ \t]*AchievementProfileLoaded\(\);', re.MULTILINE)
    if not any(call.search(p.read_bytes()) for p in out.glob('ppc_recomp.*.cpp')):
        sys.exit('Missing player 0 profile-load hook in the generated USA code')


if __name__ == '__main__':
    main()
