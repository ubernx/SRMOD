// See SrmSealedItems.h.
#include "SrmSealedItems.h"

#include <string.h>
#include "SrmCodec.h"

namespace srmd {

namespace {

inline size_t written(const CByteWriter& w) { return w.Ok() ? w.Size() : 0; }

bool control(char c) { return (unsigned char)c < 32 || c == 127; }

// Decimal digits; false: none, another character, or more than 32 bits.
bool number(const SSealedField& f, uint32_t& out)
{
	uint64_t v = 0;
	for (size_t i = 0; i < f.n; ++i)
	{
		if (f.s[i] < '0' || f.s[i] > '9') return false;
		v = v * 10 + uint32_t(f.s[i] - '0');
		if (v > 0xFFFFFFFFu) return false;
	}
	out = uint32_t(v);
	return f.n != 0;
}

}	// namespace

// ---------------------------------------------------------------------------------------------

void CSealedText::Add(const char* s, size_t n, bool clean)
{
	m_fits = m_fits && n <= m_cap - m_at;
	if (!m_fits) return;
	for (size_t i = 0; i < n; ++i) m_out[m_at + i] = clean && control(s[i]) ? '?' : s[i];
	m_at += n;
}

void CSealedText::Field(const char* s, size_t n)
{
	if (m_fields++) Add("\t", 1, false);
	Add(s, n, true);
}

void CSealedText::Field(const char* s) { Field(s ? s : "", s ? strlen(s) : 0); }

void CSealedText::Number(uint64_t v)
{
	char digits[20];
	size_t at = sizeof(digits);
	do digits[--at] = char('0' + v % 10); while (v /= 10);
	Field(digits + at, sizeof(digits) - at);
}

void CSealedText::EndLine()
{
	Add("\n", 1, false);
	if (m_fits) m_done = m_at;
	else m_ok = false;
	m_at = m_done;
	m_fields = 0;
	m_fits = true;
}

void CSealedText::Pair(const char* key, const char* value)
{
	Field(key);
	Add("=", 1, false);
	if (value) Add(value, strlen(value), true);
	EndLine();
}

void CSealedText::Pair(const char* key, uint64_t value)
{
	Field(key);
	Add("=", 1, false);
	m_fields = 0;		// no tab in front of the number
	Number(value);
	EndLine();
}

bool CSealedLines::Next(SSealedField* out, size_t cap, size_t& count)
{
	count = 0;
	if (!m_left || m_bad) return false;
	const char* const end = (const char*)memchr(m_p, '\n', m_left);
	if (!end)
	{
		m_bad = true;
		return false;
	}
	for (const char* at = m_p;;)
	{
		const char* const tab = (const char*)memchr(at, '\t', size_t(end - at));
		const char* const stop = tab ? tab : end;
		if (count < cap)
		{
			out[count].s = at;
			out[count++].n = size_t(stop - at);
		}
		if (!tab) break;
		at = tab + 1;
	}
	m_left -= size_t(end + 1 - m_p);
	m_p = end + 1;
	return true;
}

bool SealedPair(const SSealedField& line, SSealedField& key, SSealedField& value)
{
	const char* const at = line.n ? (const char*)memchr(line.s, '=', line.n) : nullptr;
	key = value = SSealedField();
	if (!at) return false;
	key.s = line.s;
	key.n = size_t(at - line.s);
	value.s = at + 1;
	value.n = line.n - key.n - 1;
	return true;
}

void PutPure(CSealedText& out, const SSealedPure& v)
{
	out.Field(v.name.s, v.name.n);
	out.Field(v.effective.s, v.effective.n);
	out.Field(v.user.s, v.user.n);
	out.Number(v.flags);
	out.Number(v.active ? 1 : 0);
	out.EndLine();
}

bool Decode(const SSealedField* fields, size_t count, SSealedPure& out)
{
	SSealedPure v = SSealedPure();
	uint32_t active = 0;
	out = v;
	if (count < kSealedPureFields || !number(fields[3], v.flags) || !number(fields[4], active) || active > 1) return false;
	v.name = fields[0];
	v.effective = fields[1];
	v.user = fields[2];
	v.active = active != 0;
	out = v;
	return true;
}

// ---------------------------------------------------------------------------------------------

bool CSealedConfig::Text(SSealedField& out)
{
	const char* const end = m_left ? (const char*)memchr(m_p, 0, m_left) : nullptr;
	if (!end) return false;
	out.s = m_p;
	out.n = size_t(end - m_p);
	m_left -= out.n + 1;
	m_p = end + 1;
	return true;
}

bool CSealedConfig::Next(SSealedField& section, SSealedField& key, SSealedField& value)
{
	if (m_left && !m_bad)
	{
		if (Text(section) && Text(key) && Text(value)) return true;
		m_bad = true;
	}
	section = key = value = SSealedField();
	return false;
}

// ---------------------------------------------------------------------------------------------

size_t EncodeParams(const SSealedParam* v, size_t count, const SSealedGear gear[2], uint8_t* out, size_t cap)
{
	if (count > kSealedMaxParams) return 0;
	CByteWriter w(out, cap);
	w.U16(uint16_t(count));
	for (size_t i = 0; i < count; ++i)
	{
		if (!v[i].name.n || v[i].name.n > kSealedParamName) return 0;
		w.U8(uint8_t(v[i].name.n));
		w.Bytes(v[i].name.s, v[i].name.n);
		w.U32(v[i].last);
		w.U32(v[i].smallest);
		w.U32(v[i].largest);
		w.U32(v[i].changes);
		w.U64(v[i].first_us);
	}
	for (int i = 0; i < 2; ++i)
	{
		if (gear[i].text.n > kSealedGearText) return 0;
		w.U64(gear[i].t_us);
		w.U16(uint16_t(gear[i].text.n));
		w.Bytes(gear[i].text.s, gear[i].text.n);
	}
	return written(w);
}

bool DecodeParams(const uint8_t* in, size_t n, SSealedParam* out, size_t cap, size_t& count, SSealedGear gear[2])
{
	CByteReader r(in, n);
	count = 0;
	gear[0] = gear[1] = SSealedGear();
	const size_t values = r.U16();
	if (!r.Ok() || values > cap || values > kSealedMaxParams) return false;
	for (size_t i = 0; i < values; ++i)
	{
		SSealedParam& v = out[i];
		v.name.n = r.U8();
		v.name.s = (const char*)r.Bytes(v.name.n);
		v.last = r.U32();
		v.smallest = r.U32();
		v.largest = r.U32();
		v.changes = r.U32();
		v.first_us = r.U64();
		if (!r.Ok() || !v.name.n || v.name.n > kSealedParamName) return false;
	}
	SSealedGear g[2];
	for (int i = 0; i < 2; ++i)
	{
		g[i].t_us = r.U64();
		g[i].text.n = r.U16();
		g[i].text.s = (const char*)r.Bytes(g[i].text.n);
		if (!r.Ok() || g[i].text.n > kSealedGearText) return false;
	}
	gear[0] = g[0];
	gear[1] = g[1];
	count = values;
	return true;
}

// ---------------------------------------------------------------------------------------------

size_t Encode(const SSealedEnd& v, uint8_t* out, size_t cap)
{
	CByteWriter w(out, cap);
	w.U32(v.kind);
	w.U32(v.left_out);
	w.U32(v.waiting);
	w.U32(v.flush);
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedEnd& out)
{
	CByteReader r(in, n);
	SSealedEnd v = SSealedEnd();
	v.kind = r.U32();
	v.left_out = r.U32();
	v.waiting = r.U32();
	if (r.Left())
		v.flush = r.U32();
	out = r.Ok() ? v : SSealedEnd();
	return r.Ok();
}

// ---------------------------------------------------------------------------------------------

size_t Encode(const SSealedWitness& v, uint8_t* out, size_t cap)
{
	CByteWriter w(out, cap);
	w.U64(v.t_us);
	w.U32(v.time_global);
	w.U32(v.flags);
	for (int i = 0; i < 3; ++i) w.U32(v.position[i]);
	for (int i = 0; i < 3; ++i) w.U32(v.velocity[i]);
	w.U32(v.state_real);
	w.U32(v.state_wishful);
	w.U32(v.state_flags);
	w.U32(v.health);
	w.U32(v.power);
	w.U32(v.seal);
	w.Bytes(v.chain, sizeof(v.chain));
	return written(w);
}

bool Decode(const uint8_t* in, size_t n, SSealedWitness& out)
{
	CByteReader r(in, n);
	SSealedWitness v = SSealedWitness();
	out = v;
	v.t_us = r.U64();
	v.time_global = r.U32();
	v.flags = r.U32();
	for (int i = 0; i < 3; ++i) v.position[i] = r.U32();
	for (int i = 0; i < 3; ++i) v.velocity[i] = r.U32();
	v.state_real = r.U32();
	v.state_wishful = r.U32();
	v.state_flags = r.U32();
	v.health = r.U32();
	v.power = r.U32();
	v.seal = r.U32();
	const uint8_t* const chain = r.Bytes(sizeof(v.chain));
	if (!chain) return false;
	memcpy(v.chain, chain, sizeof(v.chain));
	out = v;
	return true;
}

size_t Encode(const SSealedScriptFile& v, uint8_t* out, size_t cap)
{
	if (v.how < SFH_DOFILE || v.how > SFH_OPEN || v.flags > (SFF_READ | SFF_CUT | SFF_REPLACED) || !v.name.n || v.name.n > (size_t)kSealedScriptFileName ||
		v.text.n > (size_t)kSealedScriptFileText || cap < (size_t)kSealedScriptFileHead + v.name.n + v.text.n)
		return 0;
	const uint16_t name = (uint16_t)v.name.n;
	out[0] = v.how;
	out[1] = v.flags;
	memcpy(out + 2, &name, 2);
	memcpy(out + 4, &v.size, 4);
	memcpy(out + 8, v.hash.b, 32);
	memcpy(out + kSealedScriptFileHead, v.name.s, v.name.n);
	if (v.text.n)
		memcpy(out + kSealedScriptFileHead + v.name.n, v.text.s, v.text.n);
	return kSealedScriptFileHead + v.name.n + v.text.n;
}

bool Decode(const uint8_t* in, size_t n, SSealedScriptFile& out)
{
	out = SSealedScriptFile();
	if (n < (size_t)kSealedScriptFileHead)
		return false;
	uint16_t name;
	memcpy(&name, in + 2, 2);
	if (in[0] < SFH_DOFILE || in[0] > SFH_OPEN || !name || name > kSealedScriptFileName || n - kSealedScriptFileHead < name || n - kSealedScriptFileHead - name > (size_t)kSealedScriptFileText)
		return false;
	out.how = in[0];
	out.flags = in[1];
	memcpy(&out.size, in + 4, 4);
	memcpy(out.hash.b, in + 8, 32);
	out.name.s = (const char*)in + kSealedScriptFileHead;
	out.name.n = name;
	out.text.s = out.name.s + name;
	out.text.n = n - kSealedScriptFileHead - name;
	return true;
}

}	// namespace srmd
