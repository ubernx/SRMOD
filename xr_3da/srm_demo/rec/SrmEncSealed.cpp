// See SrmEncSealed.h.

#include "SrmEncSealed.h"
#include "SrmSealedPush.h"
#include "../format/SrmSealedItems.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <new>
#include <stdlib.h>
#include <string.h>

namespace srmd {

namespace {

const size_t kMaxWaiting = 8 << 20;
const size_t kMaxConfig = 4 << 20;		// of one CONFIG; that of the game has 2.4 MiB
const uint64_t kTintUs = 4000000;
const uint32_t kNoSlot = 0xFFFFFFFFu;
// A flush leaves its group below the 4 MiB that the last write of a crashed file may have (SrmStructure.cpp).
const size_t kGroupRoom = (4 << 20) - (64 << 10);
// TWIN, the heads of the PARTs and the framing of all records, for one bundle.
const size_t kBundleRest = 512;
// How long a flush holds back the seal behind it, for each of its bundles. The clock of that seal is for everybody.
const uint32_t kHoldMs = 100;
// The deflated items stand behind their raw length.
const size_t kLength = 4;

// What fits in any case into a bundle with so much room, however badly it deflates: stored blocks cost 5 bytes for every
// 16 KiB.
size_t Surely(size_t cap) { return cap - cap / 1024 - 64; }

uint32_t OneMore(uint32_t n) { return n == 0xFFFFFFFFu ? n : n + 1; }

// What the main thread needs for the tint. It gets the bits only, never the key.
struct STint
{
	SRWLOCK lock;
	bool on;
	uint8_t take_id[16];
	uint64_t start, frequency;
	uint32_t slot, bits[2];		// of the slot and the one behind it
};
STint g_tint = { SRWLOCK_INIT, false, {}, 0, 1, 0, {} };

class CTintLock
{
public:
	CTintLock() : m_priority(WriterHurry()) { AcquireSRWLockExclusive(&g_tint.lock); }
	~CTintLock()
	{
		ReleaseSRWLockExclusive(&g_tint.lock);
		WriterCalm(m_priority);
	}
	CTintLock(const CTintLock&) = delete;
	CTintLock& operator=(const CTintLock&) = delete;
private:
	int m_priority;
};

// For the reader, once per frame: the priority stays as it is, two calls of the system would cost more than all the rest.
class CTintRead
{
public:
	CTintRead() { AcquireSRWLockShared(&g_tint.lock); }
	~CTintRead() { ReleaseSRWLockShared(&g_tint.lock); }
	CTintRead(const CTintRead&) = delete;
	CTintRead& operator=(const CTintRead&) = delete;
};

}	// namespace

struct CSealedEncoder::SNode
{
	SNode* next;
	uint64_t t_us;
	size_t room, n, sent;
	uint16_t type, version;
	ESealedClass cls;
	bool more;				// the next node of the list goes on with this item
	uint8_t* Bytes() { return (uint8_t*)(this + 1); }
};

// What no other class can take. It leaves 4160 KiB for the last class: one item of 4 MiB at a time.
const size_t CSealedEncoder::kRoom[kClasses] = { 64 << 10, 512 << 10, 448 << 10, 256 << 10, 2560 << 10, 128 << 10, 64 << 10, 0 };

CSealedEncoder::CSealedEncoder(const SPublicKey* seal_key) : m_seal_key(seal_key ? *seal_key : SealPublicKey()), m_source(), m_sources(0),
	m_on(false), m_keys(), m_state(), m_bundle(0), m_beat(0), m_tint_slot(kNoSlot), m_waiting(), m_used(), m_pieces(), m_join(nullptr),
	m_bytes(0), m_left_out(0), m_no_hurry(false), m_heap(nullptr), m_memory(nullptr), m_raw(nullptr), m_plain(nullptr), m_spare(nullptr),
	m_cipher(nullptr), m_deflated(0)
{
}

CSealedEncoder::~CSealedEncoder()
{
	Wipe();
	if (m_heap)
		HeapDestroy(m_heap);
	free(m_memory);
}

bool CSealedEncoder::AddBeat(ISealedBeat* source)
{
	if (!source || m_sources == kSources)
		return false;
	m_source[m_sources++] = source;
	return true;
}

// ---------------------------------------------------------------------------------------------
// Items that wait
// ---------------------------------------------------------------------------------------------

size_t CSealedEncoder::Collected() const
{
	size_t size = 0;
	for (const SNode* node = m_pieces.first; node; node = node->next)
		size += sizeof(SNode) + node->room;
	return size;
}

// The sum of what each class has or may still claim never goes above the whole.
bool CSealedEncoder::Fits(int cls, size_t n) const
{
	const size_t size = sizeof(SNode) + n;
	if (n > kMaxWaiting || (cls == SC_CONFIG && Collected() + size > kMaxConfig))
		return false;
	if (m_used[cls] + size <= kRoom[cls])
		return true;
	size_t sum = 0;
	for (int i = 0; i < kClasses; ++i) {
		const size_t used = m_used[i] + (i == cls ? size : 0), room = i == SC_CONFIG && cls == SC_NAMES ? kMaxConfig : kRoom[i];
		sum += used > room ? used : room;
	}
	return sum <= kMaxWaiting;
}

bool CSealedEncoder::Room(uint16_t type, size_t n, ESealedClass cls) const { return m_on && Fits(cls == SC_BY_TYPE ? ClassOf(type) : cls, n); }

CSealedEncoder::SNode* CSealedEncoder::Make(uint16_t type, uint16_t version, uint64_t t_us, size_t room, ESealedClass cls)
{
	if (cls == SC_BY_TYPE)
		cls = ClassOf(type);
	if (!Fits(cls, room))
		return nullptr;
	// A heap of its own. The game reads memory that it never set (srm_demo_null_effect.py), so the bytes of megabytes of
	// items must not lie in the blocks that it gets next.
	if (!m_heap)
		m_heap = HeapCreate(0, 0, 0);
	SNode* const node = m_heap ? (SNode*)HeapAlloc(m_heap, 0, sizeof(SNode) + room) : nullptr;
	if (!node)
		return nullptr;
	node->next = nullptr;
	node->t_us = t_us;
	node->room = room;
	node->n = node->sent = 0;
	node->type = type;
	node->version = version;
	node->cls = cls;
	node->more = false;
	m_bytes += sizeof(SNode) + room;
	m_used[cls] += sizeof(SNode) + room;
	return node;
}

void CSealedEncoder::Free(SNode* node)
{
	m_bytes -= sizeof(SNode) + node->room;
	m_used[node->cls] -= sizeof(SNode) + node->room;
	HeapFree(m_heap, 0, node);
}

ESealedClass CSealedEncoder::ClassOf(uint16_t type)
{
	switch (type) {
	case SI_PARAMS: case SI_CODE: case SI_SCAN: case SI_WITNESS: case SI_PROBE:
		return SC_BEAT;
	case SI_EXTENTS: case SI_TABLE: case SI_LOOSE:
		return SC_LARGE;
	case SI_CONFIG:
		return SC_CONFIG;
	case SI_LOOSETEXT:
		return SC_TEXT;
	default:
		return SC_SHORT;
	}
}

void CSealedEncoder::Append(SList& list, SNode* node)
{
	(list.last ? list.last->next : list.first) = node;
	list.last = node;
}

void CSealedEncoder::Queue(SNode* node) { Append(m_waiting[node->cls], node); }

void CSealedEncoder::FreeList(SList& list)
{
	while (SNode* const node = list.first) {
		list.first = node->next;
		Free(node);
	}
	list = SList();
}

uint32_t CSealedEncoder::Count() const
{
	uint32_t count = m_pieces.first ? 1 : 0;
	for (const SList& list : m_waiting) {
		for (const SNode* node = list.first; node; node = node->next)
			count += node->more ? 0 : 1;
	}
	return count;
}

bool CSealedEncoder::Item(uint16_t type, uint16_t version, uint64_t t_us, const void* bytes, size_t n, ESealedClass cls)
{
	if (!m_on)
		return false;
	SNode* const node = Make(type & ~(SFS_MORE | SFS_GOES_ON), version, t_us, n, cls);
	if (!node) {
		m_left_out = OneMore(m_left_out);
		return false;
	}
	node->n = n;
	if (n)
		memcpy(node->Bytes(), bytes, n);
	Queue(node);
	return true;
}

bool CSealedEncoder::Piece(uint16_t type, uint16_t version, uint64_t t_us, const void* bytes, size_t n)
{
	if (!m_on)
		return false;
	SNode* const node = Make(type, version, t_us, n);
	if (!node) {
		PiecesDrop();
		m_left_out = OneMore(m_left_out);
		return false;
	}
	node->n = n;
	node->more = true;
	if (n)
		memcpy(node->Bytes(), bytes, n);
	Append(m_pieces, node);
	return true;
}

void CSealedEncoder::PiecesEnd()
{
	if (!m_pieces.first)
		return;
	m_pieces.last->more = false;
	SList& list = m_waiting[m_pieces.first->cls];
	(list.last ? list.last->next : list.first) = m_pieces.first;
	list.last = m_pieces.last;
	m_pieces = SList();
}

void CSealedEncoder::PiecesDrop() { FreeList(m_pieces); }

// An item whose pieces will not all come, or did not find room.
void CSealedEncoder::DropJoin(bool count)
{
	if (m_join) {
		Free(m_join);
		m_join = nullptr;
		if (count)
			m_left_out = OneMore(m_left_out);
	}
}

void CSealedEncoder::Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut&)
{
	SFactSealed f;
	if (!m_on || ring_type != RT_SEALED_ITEM || n < sizeof(f))
		return;
	memcpy(&f, p, sizeof(f));
	const uint8_t* const bytes = (const uint8_t*)p + sizeof(f);
	n -= sizeof(f);
	const uint16_t type = f.item & ~(SFS_MORE | SFS_GOES_ON);
	const bool more = (f.item & SFS_MORE) != 0;
	if (!(f.item & SFS_GOES_ON)) {
		DropJoin(true);			// the ring refused a later piece of the item before
		if (!more) {
			Item(type, f.version, t_us, bytes, n);
			return;
		}
		m_join = Make(type, f.version, t_us, f.length);
		if (!m_join)
			m_left_out = OneMore(m_left_out);
	}
	if (!m_join || m_join->type != type)
		return;					// its beginning found no room and was counted, or is older than the take
	const bool fits = n <= m_join->room - m_join->n;
	if (fits) {
		memcpy(m_join->Bytes() + m_join->n, bytes, n);
		m_join->n += n;
		if (more)
			return;
	}
	if (!fits || m_join->n != m_join->room) {
		DropJoin(true);			// a piece is missing
		return;
	}
	SNode* const node = m_join;
	m_join = nullptr;
	Queue(node);
}

void CSealedEncoder::Clear()
{
	DropJoin(false);
	PiecesDrop();
	for (SList& list : m_waiting)
		FreeList(list);
}

// ---------------------------------------------------------------------------------------------
// Bundles
// ---------------------------------------------------------------------------------------------

void CSealedEncoder::Ask(ESealedAsk why, uint64_t t_us)
{
	for (int i = 0; i < m_sources; ++i)
		m_source[i]->Beat(why, t_us, *this);
}

// The item of this type that was cut and waits for its rest in a class behind 'cls', or null.
CSealedEncoder::SNode* CSealedEncoder::Begun(int cls, uint16_t type) const
{
	while (++cls < kClasses) {
		SNode* const node = m_waiting[cls].first;		// it stays the first of its class
		if (node && node->sent && node->type == type)
			return node;
	}
	return nullptr;
}

// Lays the items one behind the other into m_raw, up to 'limit' bytes; the last one is cut when it is longer than the room.
// 'take' writes nothing and removes what the same call without it has written.
//
// A cut item goes on in the next item of its type. It stays the first of its class, so nothing comes between its pieces but items
// of the classes before it. When there is one of its type among those, the rest of the cut one is laid in front of that. This can happen to
// more than one class in the same bundle.
size_t CSealedEncoder::Walk(size_t limit, bool take)
{
	size_t at = 0;
	const SNode* early[kClasses] = {};		// the first of each class, when it is laid in front of the class; with 'take' it is gone
	// False: the bundle is full.
	const auto lay = [&](SNode* node) {
		const size_t rest = node->n - node->sent, room = limit - at;
		if (room < kSealedItemHead + (size_t)(rest ? 1 : 0))
			return false;
		const size_t part = rest < room - kSealedItemHead ? rest : room - kSealedItemHead;
		if (!take) {
			SSealedItem item = SSealedItem();
			item.type = node->type;
			item.version = node->version;
			item.more = part < rest || node->more;
			item.t_us = node->t_us;
			item.n = (uint32_t)part;
			EncodeItemHead(item, m_raw + at);
			if (part)
				memcpy(m_raw + at + kSealedItemHead, node->Bytes() + node->sent, part);
		}
		at += kSealedItemHead + part;
		if (part < rest) {
			if (take)
				node->sent += part;
			return false;
		}
		if (take) {							// it is the first of its class
			SList& list = m_waiting[node->cls];
			list.first = node->next;
			if (!list.first)
				list.last = nullptr;
			Free(node);
		}
		return true;
	};
	for (int cls = 0; cls < kClasses; ++cls) {
		for (SNode* node = m_waiting[cls].first; node;) {
			SNode* const next = node->next;
			if (node != early[cls]) {
				SNode* const begun = Begun(cls, node->type);
				const int late = begun ? begun->cls : 0;
				if (begun && begun != early[late]) {
					if (!lay(begun))
						return at;
					early[late] = take ? nullptr : begun;
				}
				if (!lay(node))
					return at;
			}
			node = next;
		}
	}
	return at;
}

// The first 'raw' bytes of m_raw as the plaintext of a bundle, in m_plain. False: they do not fit; m_plain is as before.
bool CSealedEncoder::Lay(size_t raw, size_t plain)
{
	const size_t cap = plain - kLength;
	if (!m_deflate.Compress(m_raw, raw, m_spare + kLength, cap, m_deflated))
		return false;
	for (size_t i = 0; i < kLength; ++i)
		m_spare[i] = (uint8_t)(raw >> (8 * i));
	memset(m_spare + kLength + m_deflated, 0, cap - m_deflated);
	uint8_t* const swap = m_spare;
	m_spare = m_plain;
	m_plain = swap;
	return true;
}

// As many items as fit deflated into the plaintext, in m_plain behind the length. 'limit' is what Walk has to be given to
// remove them. How well the items deflate is not known before, so this tries: everything, what fits in any case, and then
// what the rate of the last try promises.
bool CSealedEncoder::Pack(size_t plain, size_t& limit)
{
	const size_t cap = plain - kLength;
	auto attempt = [&](size_t to) {
		if (!Lay(Walk(to, false), plain))
			return false;
		limit = to;
		return true;
	};
	if (attempt(kSealedMaxItems))
		return true;
	if (!attempt(Surely(cap)))
		return false;
	for (int tries = 0; tries < 3; ++tries) {
		const uint64_t guess = (uint64_t)limit * cap / (m_deflated ? m_deflated : 1) * 15 / 16;
		const size_t next = guess < kSealedMaxItems ? (size_t)guess : (size_t)kSealedMaxItems - 1;
		if (next <= limit + limit / 16 || !attempt(next))
			break;
	}
	return true;
}

// Encrypts m_plain and puts it into the group. The number is used up whatever happens. False: the bundle is not in the file
// or not whole; the group counts the loss. flush: for the last bundle of a flush, how many it has.
bool CSealedEncoder::Write(size_t plain, uint64_t t_us, CGroupOut& out, uint32_t flush)
{
	const uint32_t bundle = m_bundle++;
	CSha256Fast hash;
	hash.Update(m_plain, plain);
	SSha256 text = hash.Final();
	if (!hash.Ok())
		text = Sha256(m_plain, plain);
	const SSha256 state = SealStateNext(m_state, bundle, text);
	const STwin twin = MakeTwin(m_keys, bundle, state);

	const uint32_t pieces = (uint32_t)((plain + kSealedPiece - 1) / kSealedPiece);
	uint8_t tag[kSealedFull / kSealedPiece][16];
	uint8_t key[32];
	BundleKey(m_keys, bundle, twin.a, key);
	bool good = true;
	for (uint32_t i = 0; good && i < pieces; ++i) {
		const size_t at = (size_t)i * kSealedPiece;
		uint8_t nonce[12], aad[kSealedAadSize];
		SealedNonce(i, nonce);
		SealedAad(out.TakeId(), bundle, i, i + 1 == pieces ? SPF_LAST : 0, aad);
		good = AeadSeal(key, nonce, aad, sizeof(aad), m_plain + at, plain - at < kSealedPiece ? plain - at : (size_t)kSealedPiece, m_cipher + at, tag[i]);
	}
	SecureWipe(key, sizeof(key));
	good = good && m_on;		// WipeNow: some of this may have been made with keys that were gone

	uint8_t body[kSealedPartMax];
	SSealedTwin head;
	head.bundle = bundle;
	memcpy(head.a, twin.a, sizeof(head.a));
	memcpy(head.b, twin.b, sizeof(head.b));
	head.flush = flush;
	if (!out.Put(BT_SEALED, t_us, SEALED_TWIN, body, good ? Encode(head, body, sizeof(body)) : SIZE_MAX))
		return false;
	// From here on the file names this state, also when a piece finds no room.
	m_state = state;
	for (uint32_t i = 0; good && i < pieces; ++i) {
		const size_t at = (size_t)i * kSealedPiece;
		SSealedPart part = SSealedPart();
		part.bundle = bundle;
		part.piece = i;
		part.flags = i + 1 == pieces ? SPF_LAST : 0;
		memcpy(part.tag, tag[i], sizeof(part.tag));
		part.n = (uint32_t)(plain - at < kSealedPiece ? plain - at : (size_t)kSealedPiece);
		part.bytes = m_cipher + at;
		good = out.Put(BT_SEALED, t_us, SEALED_PART, body, Encode(part, body, sizeof(body)));
	}
	return good;
}

// One bundle with the first of the items that wait. They stay when it could not be written.
bool CSealedEncoder::Bundle(size_t plain, uint64_t t_us, CGroupOut& out)
{
	size_t limit = 0;
	if (!Pack(plain, limit) || !Write(plain, t_us, out))
		return false;
	Walk(limit, true);
	return true;
}

// The bundle of a beat, when it is due.
void CSealedEncoder::Beat(uint64_t t_us, CGroupOut& out)
{
	const uint64_t k = t_us / kSealedBeatUs;
	if (k <= m_beat)
		return;
	m_beat = k;
	Ask(SA_BEAT, t_us);
	Bundle(SealedBeatSize(k), t_us, out);
}

// The bundles that the schedule still owes, and an END in one of its own. The seal behind them waits for a fixed time, and a
// PC that needs longer for so much text leaves the last bundles empty: the end of the game waits for this too. So that the
// work stays inside that time, a bundle with items begins only while twice the time of the longest one so far is left. The first one has
// its items whatever the time is: what every end tells stands in it.
void CSealedEncoder::Flush(ESealedAsk why, CGroupOut& out)
{
	if (!m_on)
		return;
	const uint64_t t_us = out.Now(), k = t_us / kSealedBeatUs;
	const uint32_t bundles = SealedFlushBundles(k > m_beat ? k : m_beat);
	out.HoldSeal(kHoldMs * (bundles + 1 + (k > m_beat ? 1 : 0)));
	uint64_t longest = 0;
	auto timed = [&](auto work) {
		const uint64_t before = out.HoldLeftUs();
		work();
		const uint64_t took = before - out.HoldLeftUs();
		longest = took > longest ? took : longest;
	};
	DropJoin(true);
	timed([&] { Beat(t_us, out); });		// its time has come, but not yet the seal behind it
	Ask(why, t_us);
	if (why == SA_TAKE_END && m_pieces.first) {
		PiecesDrop();
		m_left_out = OneMore(m_left_out);
	}
	// The writer closes the group before a flush, so there is room but for a flood of other records at the same moment.
	uint32_t written = 0;
	for (uint32_t i = 0; i < bundles && out.Bytes() + kSealedFull + kSealedSmall + 2 * kBundleRest <= kGroupRoom; ++i) {
		++written;
		if (m_no_hurry || !i || out.HoldLeftUs() > 2 * longest)
			timed([&] { Bundle(kSealedFull, t_us, out); });
		else if (Lay(0, kSealedFull))
			Write(kSealedFull, t_us, out);
	}

	SSealedEnd e;
	e.kind = why == SA_TAKE_END ? SEK_TAKE_END : SEK_SNAPSHOT;
	e.left_out = m_left_out;
	e.waiting = Count();
	e.flush = written + 1;
	SSealedItem item = SSealedItem();
	item.type = SI_END;
	item.version = 1;
	item.t_us = t_us;
	item.n = kSealedEndSize;
	EncodeItemHead(item, m_raw);
	const size_t raw = kSealedItemHead + Encode(e, m_raw + kSealedItemHead, kSealedEndSize);
	if (Lay(raw, kSealedSmall))
		Write(kSealedSmall, t_us, out, written + 1);
}

// ---------------------------------------------------------------------------------------------
// The calls of the writer
// ---------------------------------------------------------------------------------------------

void CSealedEncoder::TakeStart(CGroupOut& out)
{
	Wipe();
	m_state = SealStateFirst(out.TakeId(), out.HeadHash());
	m_bundle = 0;
	m_left_out = 0;
	m_beat = 0;

	if (!m_memory) {
		m_memory = (uint8_t*)malloc(kSealedMaxItems + 3 * kSealedFull);
		if (m_memory && !m_deflate.Init(6)) {
			free(m_memory);
			m_memory = nullptr;
		}
		m_raw = m_memory;
		if (m_memory) {
			m_plain = m_raw + kSealedMaxItems;
			m_spare = m_plain + kSealedFull;
			m_cipher = m_spare + kSealedFull;
		}
	}
	SPublicKey ephemeral = SPublicKey();
	const ESealStep step = m_memory ? MakeTakeKeys(m_seal_key, out.TakeId(), ephemeral, m_keys) : SEAL_MEMORY;
	SSealedOpen open;
	open.version = kSealedVersion;
	open.status = (uint8_t)step;
	memcpy(open.key_id, SealKeyId(m_seal_key).b, sizeof(open.key_id));
	memcpy(open.ephemeral, ephemeral.xy, sizeof(open.ephemeral));
	uint8_t body[kSealedOpenSize];
	m_on = out.Put(BT_SEALED, 0, SEALED_OPEN, body, Encode(open, body, sizeof(body))) && step == SEAL_OK;
	if (!m_on) {
		Wipe();
		return;
	}
	Tint(0, out);
	Ask(SA_TAKE_START, 0);
}

void CSealedEncoder::Idle(uint64_t t_us, CGroupOut& out)
{
	if (!m_on)
		return;
	Tint(t_us, out);
}

// Not in Idle: a due seal follows it at once, and its clock would tell everybody how long the bundle took, which depends on
// what is in it.
void CSealedEncoder::AfterSeal(uint64_t t_us, CGroupOut& out)
{
	if (m_on)
		Beat(t_us, out);
}

void CSealedEncoder::TakeEnd(CGroupOut& out)
{
	Flush(SA_TAKE_END, out);
	Wipe();
}

void CSealedEncoder::Wipe()
{
	m_on = false;
	SecureWipe(&m_keys, sizeof(m_keys));
	Clear();
	if (m_tint_slot != kNoSlot) {
		CTintLock hold;
		g_tint.on = false;
		SecureWipe(g_tint.bits, sizeof(g_tint.bits));
	}
	m_tint_slot = kNoSlot;
}

// m_on comes first: whoever has read a wiped key sees it false afterwards (Write).
void CSealedEncoder::WipeNow()
{
	m_on = false;
	SecureWipe(&m_keys, sizeof(m_keys));
}

bool CSealedEncoder::ProbeValue(uint32_t n, uint64_t& value) const
{
	uint8_t number[4], mac[32];
	for (int i = 0; i < 4; ++i)
		number[i] = (uint8_t)(n >> (8 * i));
	const SSpan parts[2] = { { "probe", 5 }, { number, sizeof(number) } };
	HmacSha256(m_keys.mark, sizeof(m_keys.mark), parts, 2, mac);
	value = 0;
	for (int i = 0; i < 8; ++i)
		value |= (uint64_t)mac[i] << (8 * i);
	return m_on;
}

// ---------------------------------------------------------------------------------------------
// The tint
// ---------------------------------------------------------------------------------------------

// The bits of the next slot are made 4 s before they are needed, so the main thread has them at once when it begins.
void CSealedEncoder::Tint(uint64_t t_us, const CGroupOut& out)
{
	const uint32_t slot = (uint32_t)(t_us / kTintUs);
	if (slot == m_tint_slot)
		return;
	const uint32_t bits[2] = { TintBits(m_keys, slot), TintBits(m_keys, slot + 1) };
	m_tint_slot = slot;
	CTintLock hold;
	g_tint.on = true;
	memcpy(g_tint.take_id, out.TakeId(), sizeof(g_tint.take_id));
	g_tint.start = out.QpcStart();
	g_tint.frequency = out.QpcFrequency();
	g_tint.slot = slot;
	memcpy(g_tint.bits, bits, sizeof(g_tint.bits));
}

bool SealedTintWord(const uint8_t take_id[16], uint64_t qpc, uint32_t& slot, uint32_t& bits)
{
	slot = bits = 0;
	CTintRead hold;
	if (!g_tint.on || memcmp(g_tint.take_id, take_id, sizeof(g_tint.take_id)))
		return false;
	const uint32_t now = (uint32_t)(TakeTimeUs(qpc, g_tint.start, g_tint.frequency) / kTintUs);
	if (now != g_tint.slot && now != g_tint.slot + 1)
		return false;
	slot = now;
	bits = g_tint.bits[now - g_tint.slot];
	return true;
}

// ---------------------------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------------------------

CSealedEncoder& SealedEncoder()
{
	alignas(CSealedEncoder) static uint8_t place[sizeof(CSealedEncoder)];
	static CSealedEncoder* const encoder = new (place) CSealedEncoder();
	return *encoder;
}

namespace {

// Registered before main like the other encoders.
struct SRegister
{
	SRegister() { WriterRegister(RT_SEALED, &SealedEncoder()); }
};
SRegister s_register;

}	// namespace

}	// namespace srmd
