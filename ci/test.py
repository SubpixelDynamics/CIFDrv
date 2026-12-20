"""Run generated host tests away from the working tree."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    for name in ("Src", "Inc", "tests"):
        shutil.copytree(root / name, work / name)

    for engine in (1, 2):
        subprocess.run(["cl", "/nologo", "/O2", "/MT", "/GX", "/Itests", "/IInc",
                        f"/DCIFDRV_ENGINE={engine}", "tests/cache.cpp", "/Fecache.exe"],
                       check=True, cwd=work)
        subprocess.run([str(work / "cache.exe")], check=True, cwd=work)

    for test in ("state", "restore", "geometry", "present", "frame", "layout",
                 "fog", "queue", "lighting", "clipcost"):
        subprocess.run([sys.executable, "-B", f"tests/{test}.py"], check=True, cwd=work)
