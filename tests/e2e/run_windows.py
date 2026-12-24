# Run the E2E tests in an own REAPER instance with an own profile (Windows).
# usage: python run_windows.py <reaper.exe> <reaper_reabeat-x64.dll> <onnxruntime.dll> <new work dir> [test letters] [ortclash .dll] [other onnxruntime.dll]
#   ONNX Runtime: the library under any file name, or "none" to test ReaBeat without it.
#   The last two arguments load another extension with another ONNX Runtime first (ortclash/build.bat).
# Needs a desktop session. Stops only the REAPER it started. Exit code 0 = all tests passed.
import os
import shutil
import subprocess
import sys
import time

if len(sys.argv) < 5:
    sys.exit(__doc__ or "usage: run_windows.py <reaper.exe> <plugin.dll> <onnxruntime.dll> <new work dir> [letters]")
reaper, plugin, ort, work = sys.argv[1:5]
only = sys.argv[5] if len(sys.argv) > 5 else ""
here = os.path.dirname(os.path.abspath(__file__))
os.mkdir(work)  # must be new: generated media, projects and renders go here
work = os.path.abspath(work)
profile = os.path.join(work, "profile")
os.makedirs(os.path.join(profile, "UserPlugins"))
os.makedirs(os.path.join(profile, "Scripts"))
os.makedirs(os.path.join(work, "novst"))
shutil.copy(plugin, os.path.join(profile, "UserPlugins", "reaper_reabeat-x64.dll"))
if ort != "none":
    shutil.copy(ort, os.path.join(profile, "UserPlugins", "reabeat_onnxruntime-x64.dll"))
# [audioconfig] mode=4 = dummy audio: a fresh profile otherwise stops on the audio device dialog
with open(os.path.join(profile, "reaper.ini"), "w") as f:
    f.write("[reaper]\ndefsplash=0\nsplashupdcheck=0\nautosavemode=0\nloadlastproj=0\nvstpath64=%s\n"
            "[audioconfig]\nmode=4\n[nag]\nnag=65535\n[verchk]\nlastt=2000000000\n" % os.path.join(work, "novst"))
with open(os.path.join(profile, "Scripts", "__startup.lua"), "w") as f:
    f.write('dofile("%s/run_all.lua")\n' % here.replace("\\", "/"))
env = dict(os.environ, REABEAT_E2E_WORK=work.replace("\\", "/"), REABEAT_E2E_QUIT="1", REABEAT_E2E_ONLY=only)
env.setdefault("REABEAT_TEST_API", "1")
if ort == "none":
    env["REABEAT_E2E_NO_ORT"] = "1"
if len(sys.argv) > 7:
    shutil.copy(sys.argv[6], os.path.join(profile, "UserPlugins", "reaper_aaa_ortclash.dll"))
    env["REABEAT_ORTCLASH_LIB"] = os.path.abspath(sys.argv[7])
proc = subprocess.Popen([reaper, "-newinst", "-nosplash", "-ignoreerrors", "-cfgfile", os.path.join(profile, "reaper.ini")],
                        env=env, cwd=work)
deadline = time.time() + int(os.environ.get("REABEAT_E2E_TIMEOUT", "900"))  # the long-material test alone can take a minute
while proc.poll() is None and time.time() < deadline:
    time.sleep(1)
if proc.poll() is None:
    print("TIMEOUT, stopping own pid %d" % proc.pid)
    proc.terminate()
results = os.path.join(work, "results.txt")
text = open(results).read() if os.path.exists(results) else "(no results.txt: the startup script did not run)\n"
sys.stdout.write(text)
last = text.strip().splitlines()[-1] if text.strip() else ""
sys.exit(0 if last.startswith("RESULT ") and last.endswith(" 0 failed") else 1)
