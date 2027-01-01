"""Hunt for the Bar difference: runs baseline_bar repeatedly with the dev host's contact dump on.

Each repetition runs "tas_harness.py baseline_bar --early <mode>" with the scenario and its test
file unchanged, except that the text the scenario installs gets
"tas_editor_dev contactdump 1 <from_tick> <to_tick>" after "@wait_menu" (from_tick < 0: no dump).
The harness output, the game logs and the traces of every repetition are copied to
intermediate/bar/<tag>_rep<n> of this checkout (the harness overwrites them on the next run). The hunt
stops after <stop_after> failing repetitions or after <max> repetitions.

Usage, from the checkout root, with the lane's game copy and instance:
  TAS_GAME_ROOT=<game copy> TAS_INSTANCE=<lane> python tools/tas_bar_hunt.py <tag> <max> <stop_after> <from_tick> <to_tick> [early]
Compare the dumps of one game log with tools/tas_contact_dump_compare.py.
"""
import io
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

RUNNER = r'''
import os, sys
root = sys.argv[1]
os.chdir(root)
sys.path.insert(0, os.path.join(root, "tools"))
import tas_harness
_install_test = tas_harness.install_test
def install_test(name, text):
	if name == "baseline_bar" and int(sys.argv[2]) >= 0:
		text = text.replace("@wait_menu\n", "@wait_menu\ntas_editor_dev contactdump 1 %s %s\n" % (sys.argv[2], sys.argv[3]), 1)
	return _install_test(name, text)
tas_harness.install_test = install_test
sys.exit(tas_harness.main(["baseline_bar", "--early", sys.argv[4]]))
'''


def main(argv):
	if len(argv) < 5:
		print(__doc__, file=sys.stderr)
		return 2
	tag, rep_max, stop_after, t0, t1 = argv[0], int(argv[1]), int(argv[2]), int(argv[3]), int(argv[4])
	early = argv[5] if len(argv) > 5 else "1"
	out_root = os.path.join(ROOT, "intermediate", "bar")
	os.makedirs(out_root, exist_ok=True)
	runner = os.path.join(out_root, "bar_runner.py")
	with open(runner, "w") as f:
		f.write(RUNNER)
	fails = 0
	rep = 0
	for rep in range(1, rep_max + 1):
		dest = os.path.join(out_root, "%s_rep%d" % (tag, rep))
		if os.path.exists(dest):
			shutil.rmtree(dest)
		os.makedirs(dest)
		# The logs folder keeps the logs of earlier runs: only this run's logs are wanted.
		logs = os.path.join(ROOT, "intermediate", "tas_tests", "logs")
		if os.path.isdir(logs):
			shutil.rmtree(logs)
		p = subprocess.run([sys.executable, runner, ROOT, str(t0), str(t1), early], cwd=ROOT,
			stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
		text = p.stdout.decode("utf-8", "replace")
		with io.open(os.path.join(dest, "out.txt"), "w", encoding="utf-8") as f:
			f.write(text)
		for sub in ("logs", "traces"):
			src = os.path.join(ROOT, "intermediate", "tas_tests", sub)
			if os.path.isdir(src):
				shutil.copytree(src, os.path.join(dest, sub))
		failed = [l for l in text.splitlines() if l.startswith("FAIL")]
		warn = [l for l in text.splitlines() if l.startswith("WARN")]
		print("rep %d exit %d fails %d %s %s" % (rep, p.returncode, len(failed), " | ".join(failed), " | ".join(warn)), flush=True)
		if failed:
			fails += 1
			if fails >= stop_after:
				break
	print("done reps=%d fails=%d" % (rep, fails), flush=True)
	return 0


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
