#!/usr/bin/env python3
"""Read-only probe of a S.T.A.L.K.E.R. SoC .sav file.

Layout (xr_3da/xrGame/alife_storage_manager.cpp): u32 unpacked size + LZO1X stream. The unpacked data
is a chunk list (u32 id, u32 size, payload): header, time_manager, spawns, objects (id 2), registry.
The object chunk holds u32 count, then per object a u16-sized M_SPAWN packet and a u16-sized M_UPDATE
packet (alife_object_registry.cpp save / CSE_Abstract::Spawn_Write).

Per object the probe reports section, name, id, parent, position, client_data size and, for space
restrictors (logic header at client_data offset 0) and physics objects (offset 1),
the four xr_logic.save_obj strings plus the s32 activation field.

Usage:
    sav_probe.py SAVE                 summary
    sav_probe.py SAVE --list          summary and one line per object
    sav_probe.py SAVE --json          machine readable (objects included)
    sav_probe.py --compare A B        compare the empty-header restrictor id sets (exit 0 when equal)
    sav_probe.py --compare A B --json same, machine readable

--compare decides on the space restrictors with an EMPTY logic header: that set is the signature of a
hard reload (a save made after the level spawned and before the actor's first update). It prints the
empty counts, the ids only in A / only in B and, as an extra information line, the "not populated"
sets (empty plus without header; 700 restrictors of offline levels have no client data at all).
--json keys: equal_empty, empty_only_a, empty_only_b (the decision) and equal, only_a, only_b,
in_one_only (the not-populated comparison). Importable: probe(path), empty_ids(probe(path)).
The level name printed in the summary can be stale.
"""
import argparse
import json
import re
import struct
import sys


# ---------------------------------------------------------------- LZO1X (port of tas_scenarios/project_status.py)

def lzo1x_decompress(data, size):
	"""The reference LZO1X decoder for a trusted stream of exactly size bytes."""
	out = bytearray()
	ip = 0
	t = 0

	def long_length(base):
		nonlocal ip
		n = 0
		while data[ip] == 0:
			n += 255
			ip += 1
		n += base + data[ip]
		ip += 1
		return n

	def copy_match(dist, length):
		start = len(out) - dist
		if dist >= length:
			out.extend(out[start:start + length])
		else:
			for i in range(length):
				out.append(out[start + i])

	if data[ip] > 17:
		t = data[ip] - 17
		ip += 1
		if t < 4:
			state = "match_next"
		else:
			out += data[ip:ip + t]
			ip += t
			state = "first_literal_run"
	else:
		state = "loop"
	while True:
		if state == "loop":
			t = data[ip]
			ip += 1
			if t >= 16:
				state = "match"
				continue
			if t == 0:
				t = long_length(15)
			out += data[ip:ip + t + 3]
			ip += t + 3
			state = "first_literal_run"
		if state == "first_literal_run":
			t = data[ip]
			ip += 1
			if t >= 16:
				state = "match"
				continue
			dist = 1 + 0x0800 + (t >> 2) + (data[ip] << 2)
			ip += 1
			copy_match(dist, 3)
			state = "match_done"
		if state == "match":
			if t >= 64:
				dist = 1 + ((t >> 2) & 7) + (data[ip] << 3)
				ip += 1
				length = (t >> 5) + 1
			elif t >= 32:
				t &= 31
				if t == 0:
					t = long_length(31)
				dist = 1 + (data[ip] >> 2) + (data[ip + 1] << 6)
				ip += 2
				length = t + 2
			elif t >= 16:
				dist = (t & 8) << 11
				t &= 7
				if t == 0:
					t = long_length(7)
				dist += (data[ip] >> 2) + (data[ip + 1] << 6)
				ip += 2
				if dist == 0:
					if len(out) != size or ip != len(data):
						raise ValueError("the stream unpacks to %d bytes, wanted %d" % (len(out), size))
					return bytes(out)
				dist += 0x4000
				length = t + 2
			else:
				dist = 1 + (t >> 2) + (data[ip] << 2)
				ip += 1
				length = 2
			copy_match(dist, length)
			state = "match_done"
		if state == "match_done":
			t = data[ip - 2] & 3
			if t == 0:
				state = "loop"
				continue
			state = "match_next"
		if state == "match_next":
			out += data[ip:ip + t]
			ip += t
			t = data[ip]
			ip += 1
			state = "match"


def unpack(path):
	with open(path, "rb") as f:
		packed = f.read()
	size = struct.unpack_from("<I", packed)[0]
	return lzo1x_decompress(packed[4:], size)


# ---------------------------------------------------------------- parsing

OBJECT_CHUNK = 2
LEVEL_RE = re.compile(rb"(l\d\d[a-z]?_[a-z0-9_]+)\x00")


def find_chunk(data, wanted):
	at = 0
	while at + 8 <= len(data):
		chunk, length = struct.unpack_from("<II", data, at)
		length &= 0x7fffffff
		if (chunk & 0x7fffffff) == wanted:
			return at + 8, length
		at += 8 + length
	raise ValueError("chunk %d not found" % wanted)


def cstr(data, at, end):
	"""(text, next offset) of the zero terminated string at at, or None when it does not fit."""
	z = data.find(b"\x00", at, end)
	if z < 0:
		return None
	return data[at:z].decode("latin-1"), z + 1


def printable(s):
	return all(32 <= ord(c) < 127 for c in s)


def logic_header(cd, shift):
	"""The xr_logic.save_obj strings of client_data cd, read from byte offset shift; None when they do not
	parse."""
	end = len(cd)
	at = shift
	strings = []
	for _ in range(4):
		r = cstr(cd, at, end) if at < end else None
		if r is None or not printable(r[0]):
			return None
		strings.append(r[0])
		at = r[1]
	activation = struct.unpack_from("<i", cd, at)[0] if at + 4 <= end else None
	return {"ini_filename": strings[0], "section_logic": strings[1], "active_section": strings[2],
			"gulag_name": strings[3], "activation": activation, "shift": shift}


def is_physics(section):
	return section.startswith("physic") or section.startswith("explosive") or section == "inventory_box"


def read_objects(data):
	at, length = find_chunk(data, OBJECT_CHUNK)
	end = at + length
	count = struct.unpack_from("<I", data, at)[0]
	at += 4
	objects = []
	for _ in range(count):
		if at + 2 > end:
			raise ValueError("object chunk ends early")
		n = struct.unpack_from("<H", data, at)[0]
		sp = data[at + 2:at + 2 + n]
		at += 2 + n
		un = struct.unpack_from("<H", data, at)[0]
		up = data[at + 2:at + 2 + un]
		at += 2 + un
		p = 2		# M_SPAWN
		section, p = cstr(sp, p, len(sp))
		name, p = cstr(sp, p, len(sp))
		p += 2		# game type, RP
		pos = struct.unpack_from("<fff", sp, p)
		p += 24		# position, angle
		p += 2		# respawn time
		oid, parent = struct.unpack_from("<HH", sp, p)
		p += 6		# id, parent, phantom
		p += 2 + 2 + 2	# flags, spawn version, script version
		cd_size = struct.unpack_from("<H", sp, p)[0]
		p += 2
		cd = sp[p:p + cd_size]
		obj = {"section": section, "name": name, "id": oid, "parent": parent,
			   "pos": pos, "client_data_size": cd_size, "_cd": cd}
		if len(up) >= 2 + 4 + 4 + 1 + 12:
			obj["update_pos"] = struct.unpack_from("<fff", up, 2 + 4 + 4 + 1)
		if section == "space_restrictor":
			obj["logic"] = logic_header(cd, 0)
		elif is_physics(section):
			obj["logic"] = logic_header(cd, 1)
		objects.append(obj)
	return objects


def psy_block(cd):
	"""Level name and psy antenna state from the actor's binder tail: weather (level name stringZ + u32),
	then sr_psy_antenna.save (bool, PsyAntenna:save)."""
	for m in LEVEL_RE.finditer(cd):
		at = m.end() + 4
		if at >= len(cd) or cd[at] > 1:
			continue
		level = m.group(1).decode()
		if cd[at] == 0:
			return {"level": level, "psy": False}
		try:
			hit, snd, snd_base, mute = struct.unpack_from("<ffff", cd, at + 1)
			n = cd[at + 17]
			p = at + 18
			zones = []
			for _ in range(n):
				r = cstr(cd, p, len(cd))
				if r is None or not printable(r[0]) or not r[0]:
					raise ValueError
				inten, base, idx = struct.unpack_from("<ffH", cd, r[1])
				zones.append({"postprocess": r[0], "intensity": inten, "intensity_base": base, "idx": idx})
				p = r[1] + 10
			if n > 32:
				raise ValueError
		except (ValueError, struct.error):
			continue
		return {"level": level, "psy": True, "hit_intensity": hit, "sound_intensity": snd,
				"sound_intensity_base": snd_base, "mute_sound_threshold": mute, "postprocess": zones}
	return None


def probe(path):
	data = unpack(path)
	objects = read_objects(data)
	restrictors = [o for o in objects if o["section"] == "space_restrictor"]
	empty, populated, nodata = [], [], []
	for o in restrictors:
		lg = o.get("logic")
		if lg is None:
			nodata.append(o)
		elif lg["ini_filename"] == "":
			empty.append(o)
		else:
			populated.append(o)
	actor = next((o for o in objects if o["section"] == "actor"), None)
	psy = psy_block(actor["_cd"]) if actor else None
	result = {
		"file": path,
		"unpacked_bytes": len(data),
		"object_count": len(objects),
		"level": psy["level"] if psy else None,
		"restrictors": {"total": len(restrictors), "empty": len(empty), "populated": len(populated),
						"no_logic_header": len(nodata)},
		"empty_restrictors": [{"id": o["id"], "name": o["name"]} for o in empty],
		"actor": None,
		"psy_antenna": psy,
		"objects": [],
	}
	if actor:
		result["actor"] = {"id": actor["id"], "pos": actor["pos"], "update_pos": actor.get("update_pos")}
	for o in objects:
		d = {k: v for k, v in o.items() if not k.startswith("_")}
		result["objects"].append(d)
	return result


# ---------------------------------------------------------------- output

def fmt_pos(p):
	return "(%.3f, %.3f, %.3f)" % tuple(p) if p else "-"


def print_summary(r, list_objects):
	print("file:    %s" % r["file"])
	print("objects: %d (%d bytes unpacked)" % (r["object_count"], r["unpacked_bytes"]))
	print("level:   %s (weather manager update_level; can be stale)" % r["level"])
	rs = r["restrictors"]
	print("space_restrictor: %d total, %d empty header, %d populated, %d without header" % (
		rs["total"], rs["empty"], rs["populated"], rs["no_logic_header"]))
	if r["empty_restrictors"]:
		print("empty restrictors (id name):")
		for e in r["empty_restrictors"]:
			print("  %5d %s" % (e["id"], e["name"]))
	a = r["actor"]
	if a:
		print("actor:   id %d spawn pos %s update pos %s" % (a["id"], fmt_pos(a["pos"]), fmt_pos(a["update_pos"])))
	psy = r["psy_antenna"]
	if psy is None:
		print("psy:     not found")
	elif not psy["psy"]:
		print("psy:     flag 0")
	else:
		print("psy:     flag 1 hit %.4f sound %.4f sound_base %.4f mute %.4f" % (
			psy["hit_intensity"], psy["sound_intensity"], psy["sound_intensity_base"], psy["mute_sound_threshold"]))
		for z in psy["postprocess"]:
			print("         pp %s intensity %.4f base %.4f idx %d" % (
				z["postprocess"], z["intensity"], z["intensity_base"], z["idx"]))
	if list_objects:
		print("objects (id parent section name pos client_data [logic]):")
		for o in r["objects"]:
			line = "  %5d %5d %-28s %-32s %s cd=%d" % (o["id"], o["parent"], o["section"], o["name"],
														fmt_pos(o["pos"]), o["client_data_size"])
			lg = o.get("logic")
			if lg:
				line += " logic=[%r %r %r %r] act=%s" % (lg["ini_filename"], lg["section_logic"],
														 lg["active_section"], lg["gulag_name"], lg["activation"])
			elif "logic" in o:
				line += " logic=none"
			print(line)


def restrictor_state(r):
	state = {}
	for o in r["objects"]:
		if o["section"] == "space_restrictor":
			lg = o.get("logic")
			state[o["id"]] = (o["name"], "nodata" if lg is None else "empty" if lg["ini_filename"] == "" else "populated")
	return state


def empty_ids(result):
	"""The ids of the space restrictors with an empty logic header (the hard-reload signature) of a probe result."""
	return {i for i, v in restrictor_state(result).items() if v[1] == "empty"}


def compare_sets(a, b):
	"""The empty-header and not-populated restrictor id sets of two probe results."""
	sa, sb = restrictor_state(a), restrictor_state(b)
	return {
		"sa": sa, "sb": sb,
		"empty_a": {i for i, v in sa.items() if v[1] == "empty"},
		"empty_b": {i for i, v in sb.items() if v[1] == "empty"},
		"np_a": {i for i, v in sa.items() if v[1] != "populated"},
		"np_b": {i for i, v in sb.items() if v[1] != "populated"},
	}


def compare(a, b):
	"""Print the comparison; TRUE when both saves have the same empty-header restrictor id set."""
	c = compare_sets(a, b)
	sa, sb, ea, eb = c["sa"], c["sb"], c["empty_a"], c["empty_b"]
	print("A %s: %d restrictors, %d empty header" % (a["file"], len(sa), len(ea)))
	print("B %s: %d restrictors, %d empty header" % (b["file"], len(sb), len(eb)))
	print("same empty id sets: %s" % (ea == eb))
	for label, ids in (("only in A", sorted(ea - eb)), ("only in B", sorted(eb - ea))):
		print("%s: %d" % (label, len(ids)))
		for i in ids:
			print("  %5d %s" % (i, (sa.get(i) or sb.get(i))[0]))
	print("info: not populated (empty or without header): A %d, B %d, same id sets: %s" % (
		len(c["np_a"]), len(c["np_b"]), c["np_a"] == c["np_b"]))
	missing = sorted(set(sa) ^ set(sb))
	print("restrictor ids present in one save only: %d" % len(missing))
	for i in missing:
		print("  %5d %s" % (i, (sa.get(i) or sb.get(i))[0]))
	return ea == eb


def main(argv=None):
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("save", nargs="?")
	ap.add_argument("--compare", nargs=2, metavar=("A", "B"))
	ap.add_argument("--json", action="store_true")
	ap.add_argument("--list", action="store_true", help="one line per object")
	args = ap.parse_args(argv)
	if args.compare:
		a, b = probe(args.compare[0]), probe(args.compare[1])
		if args.json:
			c = compare_sets(a, b)
			ea, eb, na, nb = c["empty_a"], c["empty_b"], c["np_a"], c["np_b"]
			print(json.dumps({"equal_empty": ea == eb, "empty_only_a": sorted(ea - eb), "empty_only_b": sorted(eb - ea),
							  "equal": na == nb, "only_a": sorted(na - nb), "only_b": sorted(nb - na),
							  "in_one_only": sorted(set(c["sa"]) ^ set(c["sb"]))}))
			return 0 if ea == eb else 1
		return 0 if compare(a, b) else 1
	if not args.save:
		ap.error("a save file or --compare A B is required")
	r = probe(args.save)
	if args.json:
		print(json.dumps(r))
	else:
		print_summary(r, args.list)
	return 0


if __name__ == "__main__":
	sys.exit(main())
