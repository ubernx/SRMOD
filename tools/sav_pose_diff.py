"""Whole-save pose check of two SoC saves (plan 2026-12-05 level_hardreload entry poses, 5.2). Read-only.

usage: python tools/sav_pose_diff.py AUTOSAVE INPLACE [--named NAME]

Compares every object of the in-place save (B, the level_hardreload's dead quicksave) with the same entry's fresh
change_level autosave (A). Hard conditions H1..H4 (each count 0 and the same object IDs in both saves = PASS, exit 0;
otherwise exit 1), then the INFO lines, the restrictor ID sets and the class table of every remaining difference.

	H1  objects with a different spawn position or angle;
	H2  objects whose spawn packet grew after the client data (saved bones added), the helicopter included;
	H3  parentless creatures with different update bytes 11..38 (position, o_model, o_torso);
	H4  parentless items whose spawn packet differs or whose update differs outside bytes 6..9. Exemption: client data
	    that A has and B lacks (offline ground items lose their client data; they have no client object).
	INFO the actor's spawn packet after the client data (its saved bones) is equal.

Packet layout (offsets from the packet's first byte, the 2-byte message id included). Spawn: message id (2),
section\\0, name\\0, game id (1), rp (1), position (12), angle (12), respawn, id, parent, phantom, flags, version
(6 x u16), script version (u16, when version > 69), client data size (u16), client data, then the tail: spawn id (u16),
state size (u16), STATE. Update: message id (2), then the class's UPDATE_Write (creature: health 2..5, time stamp 6..9,
flags 10, position 11..22, o_model 23..26, o_torso 27..38; inventory item: condition 2..5, time stamp 6..9, item count
10..11, position 12..23, then the physics state when the count is not 0).

Families, by the update packet (measured on a Radar entry autosave: crow 42, monsters 54, stalkers 55..86, actor 63;
items 12..38 and 89..98): creature = section "actor" or "stalker*", or update length 39..88; item = any other object
with an update of 12 bytes or more.

Importable: compare(a, b) -> {"count", "one_only", "hard" (H1..H4 lists), "classes", "examples", "info"};
named(a, b, name) -> (tail grew, update 11..38 differs) or None; restrictor_sets(path) -> {"empty", "populated",
"nohdr"} ID sets (tools/sav_probe.py restrictor_state).
"""
import os
import struct
import sys
from collections import Counter, defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sav_probe  # noqa: E402

NO_PARENT = 0xFFFF
HARD = ("H1", "H2", "H3", "H4")
TEXT = {"H1": "spawn position or angle differs", "H2": "spawn packet grew after the client data (saved bones added)",
	"H3": "parentless creature: update bytes 11..38 differ",
	"H4": "parentless item: spawn differs (beyond lost client data) or update differs outside bytes 6..9"}


def objects(path):
	"""{id: {"section", "name", "parent", "pos", "sp", "up"}} of the object chunk of a save (spawn and update packets)."""
	data = sav_probe.unpack(path)
	at, length = sav_probe.find_chunk(data, sav_probe.OBJECT_CHUNK)
	count = struct.unpack_from("<I", data, at)[0]
	at += 4
	out = {}
	for _ in range(count):
		n = struct.unpack_from("<H", data, at)[0]
		sp = bytes(data[at + 2:at + 2 + n])
		at += 2 + n
		un = struct.unpack_from("<H", data, at)[0]
		up = bytes(data[at + 2:at + 2 + un])
		at += 2 + un
		p = 2
		section, p = sav_probe.cstr(sp, p, len(sp))
		name, p = sav_probe.cstr(sp, p, len(sp))
		p += 2
		pos = struct.unpack_from("<fff", sp, p)
		p += 24 + 2
		oid, parent = struct.unpack_from("<HH", sp, p)
		out[oid] = {"section": section, "name": name, "parent": parent, "pos": pos, "sp": sp, "up": up}
	return out


def split(sp):
	"""The parts of a spawn packet: pos, ang (12 bytes each), head (game id, rp, the u16 fields up to the client data
	size), cd (client data), tail (spawn id, state size, STATE), parent."""
	q = 2
	q = sp.index(b"\0", q) + 1
	q = sp.index(b"\0", q) + 1
	q0 = q
	q += 2
	pos = sp[q:q + 12]
	ang = sp[q + 12:q + 24]
	q += 24
	resp, oid, par, ph, fl, ver = struct.unpack_from("<HHHHHH", sp, q)
	q += 12
	if ver > 69:
		q += 2
	cds = struct.unpack_from("<H", sp, q)[0]
	return {"pos": pos, "ang": ang, "head": sp[q0:q0 + 2] + sp[q0 + 26:q], "cd": sp[q + 2:q + 2 + cds],
		"tail": sp[q + 2 + cds:], "parent": par}


def family(section, up):
	if section == "actor" or section.startswith("stalker") or 39 <= len(up) <= 88:
		return "creature"
	return "item" if len(up) >= 12 else "other"


def compare(a_path, b_path):
	A = objects(a_path)
	B = objects(b_path)
	h = dict((k, []) for k in HARD)
	cls = Counter()
	ex = defaultdict(list)
	info = {}
	for oid in sorted(set(A) & set(B)):
		a, b = A[oid], B[oid]
		sa, sb = split(a["sp"]), split(b["sp"])
		ua, ub = a["up"], b["up"]
		tag = "%d:%s" % (oid, a["name"])
		top = sa["parent"] == NO_PARENT and sb["parent"] == NO_PARENT
		fam = family(a["section"], ua)
		if sa["pos"] != sb["pos"] or sa["ang"] != sb["ang"]:
			h["H1"].append(tag)
		if len(sb["tail"]) > len(sa["tail"]):
			h["H2"].append(tag)
		n = min(len(ua), len(ub), 39)
		if top and fam == "creature" and ua[11:n] != ub[11:n]:
			h["H3"].append(tag)
		if top and fam == "item":
			lost_cd = len(sa["cd"]) > 0 and len(sb["cd"]) == 0		# an offline object that lost its client data
			sp_eq = (sa["pos"], sa["ang"], sa["head"][:-2], sa["tail"]) == (sb["pos"], sb["ang"], sb["head"][:-2], sb["tail"]) \
				and (sa["cd"] == sb["cd"] or lost_cd)
			up_eq = len(ua) == len(ub) and ua[:6] + ua[10:] == ub[:6] + ub[10:]
			if not (sp_eq and up_eq):
				h["H4"].append(tag)
		if oid == 0:
			info["actor spawn tail (saved bones) equal"] = sa["tail"] == sb["tail"]
		tags = []
		if sa["pos"] != sb["pos"]:
			tags.append("pos")
		if sa["ang"] != sb["ang"]:
			tags.append("ang")
		if sa["head"][:-2] != sb["head"][:-2]:
			tags.append("head")
		if sa["cd"] != sb["cd"]:
			tags.append("cd(%s)" % ("0->n" if not sa["cd"] else ("n->0" if not sb["cd"] else "n->n")))
		if sa["tail"] != sb["tail"]:
			tags.append("tail(%s)" % ("grow" if len(sb["tail"]) > len(sa["tail"]) else ("shrink" if len(sb["tail"]) < len(sa["tail"]) else "same")))
		if ua != ub:
			if len(ua) != len(ub):
				tags.append("uplen(%d->%d)" % (len(ua), len(ub)))
			else:
				d = [i for i in range(len(ua)) if ua[i] != ub[i]]
				tags.append("up@" + ",".join(str(i) for i in d))
		if tags:
			k = ("top" if top else "child", fam, a["section"], "+".join(tags))
			cls[k] += 1
			if len(ex[k]) < 2:
				ex[k].append(tag)
	return {"count": (len(A), len(B)), "one_only": sorted(set(A) ^ set(B)), "hard": h, "classes": cls, "examples": ex, "info": info}


def passed(r):
	"""TRUE when H1..H4 are all 0 and both saves hold the same IDs."""
	return not (r["one_only"] or any(r["hard"][k] for k in HARD))


def counts(r):
	"""'H1/H2/H3/H4' counts of a compare() result."""
	return "/".join(str(len(r["hard"][k])) for k in HARD)


def named(a_path, b_path, name):
	"""For the hand-save check: (tail grew, update bytes 11..38 differ) of the object called name, or None."""
	A = objects(a_path)
	B = objects(b_path)
	for oid, a in A.items():
		if a["name"] == name and oid in B:
			sa, sb = split(a["sp"]), split(B[oid]["sp"])
			return len(sb["tail"]) > len(sa["tail"]), a["up"][11:39] != B[oid]["up"][11:39]
	return None


def restrictor_sets(path):
	"""{"empty", "populated", "nohdr"}: the space restrictor ID sets of a save by logic header (empty header, populated
	header, no header)."""
	state = sav_probe.restrictor_state(sav_probe.probe(path))
	out = {"empty": set(), "populated": set(), "nohdr": set()}
	for i, (_, kind) in state.items():
		out["nohdr" if kind == "nodata" else kind].add(i)
	return out


def class_lines(r):
	"""The class table of a compare() result as text lines."""
	out = ["class table of the differences (top/child, family, section, parts): count"]
	for k, n in sorted(r["classes"].items()):
		out.append("%5d  %-5s %-8s %-30s %-40s e.g. %s" % (n, k[0], k[1], k[2][:30], k[3][:40], ", ".join(r["examples"][k])))
	return out


def report_lines(r):
	out = ["objects A %d B %d, in one save only %d" % (r["count"][0], r["count"][1], len(r["one_only"]))]
	for k in HARD:
		lst = r["hard"][k]
		out.append("%s %s: %d %s" % (k, TEXT[k], len(lst), " ".join(lst[:10])))
	for k, v in r["info"].items():
		out.append("INFO %s: %s" % (k, v))
	return out


def main(argv):
	args = [a for a in argv]
	name = None
	if "--named" in args:
		i = args.index("--named")
		name = args[i + 1]
		del args[i:i + 2]
	if len(args) != 2:
		print(__doc__)
		return 2
	r = compare(args[0], args[1])
	for line in report_lines(r):
		print(line)
	sa, sb = restrictor_sets(args[0]), restrictor_sets(args[1])
	print("restrictor ID sets A: empty %d populated %d no header %d; B: empty %d populated %d no header %d" % (
		len(sa["empty"]), len(sa["populated"]), len(sa["nohdr"]), len(sb["empty"]), len(sb["populated"]), len(sb["nohdr"])))
	for line in class_lines(r):
		print(line)
	if name:
		print("named %s: tail grew, update 11..38 differs = %s" % (name, named(args[0], args[1], name)))
	return 0 if passed(r) else 1


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
