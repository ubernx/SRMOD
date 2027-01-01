"""Runs one harness scenario with extra console lines before the first load, and keeps what it wrote.

Every test text the scenario installs gets the given console lines right after its first "@wait_menu",
before the first load: for example "tas_editor_dev triflags 1". The scenario itself is unchanged. The
harness output, the game logs and the traces are copied to intermediate/bar/<tag> of this checkout (the
harness overwrites them on its next run).

Usage, from the checkout root, with the lane's game copy and instance:
  TAS_GAME_ROOT=<game copy> TAS_INSTANCE=<lane> python tools/tas_inject_run.py <tag> <scenario> [--early 0|1|both] [--line "<console line>"]...
The exit code is the harness's.
"""
import argparse
import io
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

RUNNER = r'''
import json, os, sys
root = sys.argv[1]
os.chdir(root)
sys.path.insert(0, os.path.join(root, "tools"))
import tas_harness
lines = json.loads(sys.argv[2])
_install_test = tas_harness.install_test
def install_test(name, text):
	if lines:
		if "@wait_menu\n" not in text:
			raise RuntimeError("test %s has no @wait_menu line to inject after" % name)
		text = text.replace("@wait_menu\n", "@wait_menu\n" + "".join(l + "\n" for l in lines), 1)
	return _install_test(name, text)
tas_harness.install_test = install_test
sys.exit(tas_harness.main(sys.argv[3:]))
'''


def main(argv):
	parser = argparse.ArgumentParser(prog="tas_inject_run.py", description=__doc__.splitlines()[0])
	parser.add_argument("tag")
	parser.add_argument("scenario")
	parser.add_argument("--early", choices=("0", "1", "both"), default=None)
	parser.add_argument("--line", action="append", default=[], help="a console line injected after @wait_menu")
	options = parser.parse_args(argv)

	import json
	out_root = os.path.join(ROOT, "intermediate", "bar")
	dest = os.path.join(out_root, options.tag)
	if os.path.exists(dest):
		shutil.rmtree(dest)
	os.makedirs(dest)
	runner = os.path.join(out_root, "inject_runner.py")
	with open(runner, "w") as f:
		f.write(RUNNER)
	# The logs and traces folders keep the files of earlier runs: only this run's are wanted.
	for sub in ("logs", "traces"):
		path = os.path.join(ROOT, "intermediate", "tas_tests", sub)
		if os.path.isdir(path):
			shutil.rmtree(path)
	harness = [options.scenario] + (["--early", options.early] if options.early else [])
	p = subprocess.run([sys.executable, runner, ROOT, json.dumps(options.line)] + harness, cwd=ROOT,
		stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
	text = p.stdout.decode("utf-8", "replace")
	with io.open(os.path.join(dest, "out.txt"), "w", encoding="utf-8") as f:
		f.write("lines: %s\n" % json.dumps(options.line))
		f.write(text)
	for sub in ("logs", "traces"):
		src = os.path.join(ROOT, "intermediate", "tas_tests", sub)
		if os.path.isdir(src):
			shutil.copytree(src, os.path.join(dest, sub))
	sys.stdout.write(text)
	print("kept in %s, exit %d" % (dest, p.returncode), flush=True)
	return p.returncode


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
