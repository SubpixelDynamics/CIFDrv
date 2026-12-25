"""Run generated host tests away from the working tree."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
# Unreal looks up every registered option in the INT file.
header = (root / "Inc/CIFDrv.h").read_text(encoding="latin1")
options = re.findall(r'new\(GetClass\(\),TEXT\("(\w+)"\)', header)
messages = (root / "CIFDrv.int").read_text(encoding="latin1")
page = 'Preferences=(Caption="ATI 3D CIF",Parent="Advanced Options",Class=CIFDrv.CIFRenderDevice,Immediate=False)'
if messages.count(page) != 1:
    raise SystemExit("Missing or duplicate Advanced Options page")
visible = {"UseBilinear", "UseVQBilinear", "WorldGamma", "UseMipmaps", "UseBlitPresent", "UseDither",
           "UseAdaptiveLighting", "UseDetailTextures", "UseLightmaps", "MaxTextureCacheMB", "VQTile", "WorldLightFloor"}
if set(options) != visible or len(options) != len(visible):
    raise SystemExit(f"Unexpected renderer settings: {options}")
for option in options:
    section = f"[CIFDrv.CIFRenderDevice.{option}]"
    if messages.count(section) != 1:
        raise SystemExit(f"Missing or duplicate localisation for {option}")

with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    for name in ("Src", "Inc", "tests"):
        shutil.copytree(root / name, work / name)

    exceptions = "/GX" if sys.argv[1:] == ["vc6"] else "/EHsc"
    subprocess.run(["cl", "/nologo", "/O2", "/MT", exceptions, "/IInc",
                    "tests/profile.cpp", "/Feprofile.exe"], check=True, cwd=work)
    subprocess.run([str(work / "profile.exe")], check=True, cwd=work)

    for engine in (225, 1, 2):
        subprocess.run(["cl", "/nologo", "/O2", "/MT", exceptions, "/Itests", "/IInc",
                        f"/DCIFDRV_ENGINE={engine}", "tests/cache.cpp", "/Fecache.exe"],
                       check=True, cwd=work)
        subprocess.run([str(work / "cache.exe")], check=True, cwd=work)

    for test in ("state", "restore", "geometry", "present", "frame", "layout",
                 "fog", "sprites", "queue", "lighting", "clipcost"):
        subprocess.run([sys.executable, "-B", f"tests/{test}.py"], check=True, cwd=work)
