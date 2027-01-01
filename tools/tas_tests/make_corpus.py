"""Writes the script corpus of the grammar tests: tools/tas_tests/corpus/tasc_<case>.ltx.

Every file is written from byte literals in binary mode, so its line endings, a byte-order
mark and control characters are exactly what the case needs. Running the script again
gives identical files. The corpus folder has a .gitattributes with "* -text", so git keeps
the bytes as well.

Usage: python tools/tas_tests/make_corpus.py
"""
import os

CORPUS_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "corpus")

CRLF = b"\r\n"


def lines(*items):
	"""The items joined with CR LF, with a CR LF after the last one as well."""
	return CRLF.join(items) + CRLF


def extended(*event_lines):
	"""An extended script with the given lines in [script_event], CR LF line ends."""
	return lines(b"[script_stats]", b"script_type = extended", b"", b"[script_event]", *event_lines)


START_ZONE = b"start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)"

CORPUS = {
	# A level script in the style of the user's own bar.ltx: many tokens per line, a trailing
	# ";" on every line, every hold name and every pulse name once.
	"tasc_plain": lines(
		b"[script_stats]",
		b"script_type = level",
		b"level_name = l05_bar",
		START_ZONE,
		b"",
		b"[script_event]",
		b"yaw(-44);pitch(25);+autosprint;+forward;",
		b"zone(324, 6, -161.75 | 2, 3, 0, 44, 90);",
		b"+jump;airborne();-jump;ground();waitPH(4);",
		b"waitMS(500);",
		b"yawspeed(240);pitchspeed(90);",
		b"+crouch;+moveleft;+moveright;+back;+walk;+left;+right;+up;+down;+leanleft;+leanright;+fire;+zoom;",
		b"inventory;medkit;bandage;sprint;drop;quicksave;quickload;jump;knife;pistol;rifle;nade;binoc;",
		b"bolt;reload;type;launcher;use;pause;escape;firemode;timeaccel;timedeccel;mouse1click;mouse2click;",
		b"cursorX(10);cursorY(20);loadingStage(3);"),

	# Section names, keys, values and keywords in other cases.
	"tasc_case": lines(
		b"[SCRIPT_STATS]",
		b"Script_Type = EXTENDED",
		b"",
		b"[Script_Event]",
		b"WAITMS(5)",
		b"+Forward",
		b"Yaw(10)",
		b"ZONE(1,2,3|1,1,1,0,0)",
		b"JUMP"),

	# Spaces inside tokens, junk after ")", several tokens without spaces, a trailing ";",
	# an empty token and leading tabs.
	"tasc_spacing": extended(
		b"+ forward",
		b"waitMS (5)",
		b"waitMS(5)x",
		b"jump;use;drop",
		b"waitMS(6);",
		b"waitPH(1);;waitPH(2)",
		b"\t\t-forward",
		b"\t waitMS(7)"),

	# Number spellings the strtod of the replayer reads, and some it does not.
	"tasc_numbers": extended(
		b"waitPH(4)",
		b"waitPH(4.0)",
		b"waitPH(+4)",
		b"waitPH(4e0)",
		b"waitPH(0x4p0)",
		b"waitPH(4.2)",
		b"waitMS(inf)",
		b"waitMS(nan)",
		b"yaw(-0)",
		b"yaw(1,5)",
		b"yaw()",
		b"loadingStage(2.5)",
		b"yawspeed(-30)"),

	# Both zone forms, a nested wrapper, uneven spacing and two invalid zones.
	"tasc_zones": extended(
		b"zone(1, 2, 3 | 4, 5, 6)",
		b"zone(zone(1,2,3|1,1,1,0,0))",
		b"zone(  1 ,2,   3|  1,1 ,1,0 ,  0 )",
		b"zone(1,2,3|1,1,1,0,0|5)",
		b"zone(1,2,3|1,1,1,0)",
		b"zone(10, 20, 30 | 2, 3, 4, 44, 90)",
		b"zone(-5.5, 0.25, 1e2 | 6, -7, 8.125)"),

	# The lift tokens (design 2026-11-21-tas-elevator): liftexit, the speed gates, liftprimer in mixed
	# case and with a key set and named arguments, liftbounce, and a liftbounce with a count above 500
	# (dropped).
	"tasc_lift": extended(
		b"liftexit()",
		b"velH(>=5);velV(<=-16)",
		b"velH(<1e-19)",
		b"velH(>0);velV(<0)",
		b"LiftPrimer(Forward, Back)",
		b"liftprimer(moveleft, back+moveright, extra=2, lead=16)",
		b"liftbounce(back, 3, 0.02, 0.01)",
		b"liftaccel(back, 3, floor=0.62);liftaccel(back, 11, floor=3, cap=6)",
		b"liftbounce(back, 501, 0, 0)",
		b"liftaccel(moveleft+forward, -17.5, final=-12, cap=0)"),

	# ceiling= of liftaccel and liftbounce (task 12, rulings S-69 to S-74): a ceiling alone, a ceilinged stage chained to a
	# stage without one, named arguments in mixed case, a bounce with a ceiling, and two dropped tokens (a floor above
	# the ceiling, a NaN ceiling).
	"tasc_lift_ceiling": extended(
		b"liftaccel(back, 11.635, ceiling=0.9)",
		b"liftaccel(back, 3, floor=0.62, cap=6, final=11, ceiling=1.2);liftaccel(back, 11, floor=3)",
		b"LiftAccel(Back, 3, Ceiling=1, Floor=0.5)",
		b"liftbounce(back, 10, 0.02, 0.01, ceiling=0.95)",
		b"liftaccel(back, 3, floor=1.5, ceiling=1)",
		b"liftbounce(back, 3, 0, 0, ceiling=nan)"),

	# The elevator optimizations (design 2026-12-04-tas-elevator-optimizations): liftprimerfast with and without lead=
	# and in mixed case, liftturn with and without a key set, a lazy liftaccel chained to a positional stage, and three
	# dropped tokens (a liftturn with a bad key, a liftaccel with both targets, a liftprimerfast without its opposite).
	"tasc_lift_opt": extended(
		b"liftprimerfast(back, forward)",
		b"LiftPrimerFast(Back, Forward, lead=5, extra=2, start=1.3)",
		b"liftturn(6.74)",
		b"liftturn(-173.604, key=back+moveleft)",
		b"liftaccel(back, lazyheight=55.13, floor=35)",
		b"liftaccel(back, lazyheight=30);liftaccel(back, 55)",
		b"liftturn(5, key=up)",
		b"liftaccel(back, 10, lazyheight=12)",
		b"liftprimerfast(back)"),

	# A level script whose start zone has no zone( ) wrapper.
	"tasc_level": lines(
		b"[script_stats]",
		b"script_type = level",
		b"level_name = L05_Bar",
		b"start_zone = 327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0",
		b"",
		b"[script_event]",
		b"+forward;waitMS(10)"),

	"tasc_default": lines(
		b"[script_stats]",
		b"script_type = default",
		b"",
		b"[script_event]",
		b"waitMS(1)"),

	# run() of an extended target, of the same target quoted with .ltx, of a missing one and
	# of a level script, with tokens before and after each.
	"tasc_include": extended(
		b"waitMS(1)",
		b"run(tasc_inc_target)",
		b"waitMS(2)",
		b"run(\"tasc_inc_target.ltx\")",
		b"waitMS(3)",
		b"run(tasc_missing)",
		b"waitMS(4)",
		b"run(tasc_plain_level)",
		b"waitMS(5)"),

	"tasc_inc_target": extended(
		b"zone(1,2,3|1,1,1,0,0)",
		b"tas_strafebot 1"),

	"tasc_plain_level": lines(
		b"[script_stats]",
		b"script_type = level",
		b"level_name = l05_bar",
		START_ZONE,
		b"",
		b"[script_event]",
		b"waitMS(7)"),

	# A run() cycle.
	"tasc_rec_a": extended(
		b"waitMS(1)",
		b"run(tasc_rec_b)",
		b"waitMS(2)"),

	"tasc_rec_b": extended(
		b"waitMS(3)",
		b"run(tasc_rec_a)",
		b"waitMS(4)"),

	# Console tokens, tokens that look like comments, and what becomes of unknown names.
	"tasc_console": extended(
		b"tas_strafebot 1",
		b"G_God On",
		b"+forward // hold",
		b"jump // x",
		b"+forward ; note",
		b"name(args)",
		b"airborne",
		b"airborne(text)",
		b"ground(1)",
		b"+trail",
		b"-trail",
		b"+ trail",
		b"+bogus"),

	# Whole-line comments, label lines, blank lines, an [editor] section before and after
	# [script_event], an unknown stats key, a header with a comment after it (not a header)
	# and [script_event] twice.
	"tasc_comments": lines(
		b"[script_stats]",
		b"script_type = extended",
		b"save_name = x",
		b"",
		b"[editor]",
		b"key1 = a",
		b"",
		b"[script_event]",
		b"; c1",
		b"waitMS(1)",
		b"// c2",
		b";@ label=\"a\"",
		b"waitMS(2)",
		b"",
		b"   ",
		b"[script_event] ; c",
		b"waitMS(3)",
		b"[editor]",
		b"key2 = b",
		b"waitMS(98)",
		b"[script_event]",
		b"waitMS(4)"),

	# Stats values with "//" tail comments, a repeated key (the last one wins, also an invalid
	# one), quoted values and a ";" comment line that holds a "=".
	"tasc_stats": lines(
		b"[script_stats]",
		b"script_type = level // tail comment",
		b"level_name = \"l05_bar\" // c",
		b"level_name = \"L01_Escape\"",
		b"start_zone = zone(1,2,3|1,1,1,0,0)",
		b"start_zone = \"zone(1,2,3|1,1,1,0,0)\"",
		b"; script_type = level",
		b"start_zone = zone(4,5,6|1,1,1,0,0) // c",
		b"",
		b"[script_event]",
		b"waitMS(1)"),

	"tasc_eol_lf": b"[script_stats]\nscript_type = extended\n\n[script_event]\nwaitMS(1)\n+forward\nwaitMS(2)\n",

	"tasc_eol_mixed": b"[script_stats]\r\nscript_type = extended\n\r\n[script_event]\nwaitMS(1)\r\n+forward\nwaitMS(2)\r\n-forward\n",

	"tasc_no_final_newline": b"[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nwaitMS(1)\r\nwaitMS(2)",

	"tasc_eol_cr": b"[script_stats]\rscript_type = extended\r\r[script_event]\rwaitMS(1)\rwaitMS(2)\r",

	"tasc_ctrl_z": b"[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nwaitMS(1)\r\nwait\x1aMS(2)\r\nwaitMS(3)\r\n",

	"tasc_nul": b"[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nwaitMS(1)\r\nwait\x00MS(2);use\r\nwaitMS(3)\r\n",

	"tasc_bom": b"\xef\xbb\xbf[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nwaitMS(1)\r\n",

	"tasc_reject_type": lines(
		b"[script_stats]",
		b"script_type = level ; note",
		b"level_name = l05_bar",
		START_ZONE,
		b"",
		b"[script_event]",
		b"waitMS(1)"),

	"tasc_reject_nolevel": lines(
		b"[script_stats]",
		b"script_type = level",
		START_ZONE,
		b"",
		b"[script_event]",
		b"waitMS(1)"),

	"tasc_reject_nozone": lines(
		b"[script_stats]",
		b"script_type = level",
		b"level_name = l05_bar",
		b"",
		b"[script_event]",
		b"waitMS(1)"),

	"tasc_reject_notype": lines(
		b"[script_stats]",
		b"level_name = l05_bar",
		b"",
		b"[script_event]",
		b"waitMS(1)"),
}


def main():
	os.makedirs(CORPUS_DIR, exist_ok=True)
	for name in sorted(CORPUS):
		with open(os.path.join(CORPUS_DIR, name + ".ltx"), "wb") as f:
			f.write(CORPUS[name])
	print("wrote %d files into %s" % (len(CORPUS), CORPUS_DIR))


if __name__ == "__main__":
	main()
