#pragma once

// The logic of srm_pure (SrmPure.h) without the engine: the rows with the player's words, the refused actions and the
// queue of command texts. Standard library only; tests/srm_pure_test.cpp.
// The table belongs to the main thread. The queue is guarded by its user.

#include <stdlib.h>
#include <string.h>

namespace srmpure
{
	enum { kRows = 96, kRefused = 64, kTextCap = 64 };
	enum { kHelper = 1, kFloat = 2, kText = 4 };	// SPR_HELPER, SPR_FLOAT, SPR_TEXT

	struct SRow
	{
		const char*	name;
		void*		var;							// NULL with kText
		unsigned	pure_word;						// kText: the bits of the float that the stock text shows
		void		(*apply_text)(const char* text_or_null);
		unsigned	flags;
		void		(*changed)();
		// The table's own, valid while it is on:
		unsigned	user;							// the player's word
		char		text[kTextCap];					// kText: the player's text
		bool		told;							// the player was told that the value has no effect now
		bool		moved;							// this switch changed the value in effect
	};

	typedef void (*ReadText)(const char* name, char* out, unsigned cap);	// the text in effect of a kText row

	class CTable
	{
	public:
		CTable() : m_read(0), m_rows(0), m_refused(0), m_on(false) {}

		void		SetReader	(ReadText read)		{ m_read = read; }
		int			Rows		() const			{ return m_rows; }
		SRow&		Row			(int i)				{ return m_row[i]; }
		bool		On			() const			{ return m_on; }

		int			Find		(const char* name) const
		{
			for (int i = 0; i < m_rows; ++i)
				if (!strcmp(m_row[i].name, name))	return i;
			return -1;
		}

		// A second row of a name replaces the first. FALSE: the table is full.
		bool		AddRow		(const SRow& row)
		{
			int i = Find(row.name);
			if (i < 0)
			{
				if (m_rows == kRows)	return false;
				i = m_rows++;
			}
			else if (m_on)
				GiveBack		(m_row[i]);
			m_row[i]			= row;
			m_row[i].user		= 0;
			m_row[i].text[0]	= 0;
			m_row[i].told		= m_row[i].moved = false;
			if (m_on)
				Keep			(m_row[i]);
			return true;
		}

		// Every value first, then the calls: a call sees the values of all rows.
		void		Engage		()
		{
			if (m_on)	return;
			for (int i = 0; i < m_rows; ++i)	Keep(m_row[i]);
			m_on = true;
			Tell();
		}
		void		Release		()
		{
			if (!m_on)	return;
			for (int i = 0; i < m_rows; ++i)	GiveBack(m_row[i]);
			m_on = false;
			Tell();
		}

		void		SetText		(int i, const char* text)	{ strncpy_s(m_row[i].text, sizeof(m_row[i].text), text, _TRUNCATE); }

		// Not the stock value, and in effect.
		bool		Active		(int i) const
		{
			const SRow& row = m_row[i];
			if (row.flags & kHelper)	return false;
			if (!(row.flags & kText))	return Word(row) != row.pure_word;
			char text[kTextCap];
			Effective(row, text);
			return Differs(row, text);
		}
		// The player's value is not the stock value; only while the table is on.
		bool		UserDiffers	(int i) const
		{
			const SRow& row = m_row[i];
			return (row.flags & kText) ? Differs(row, row.text) : row.user != row.pure_word;
		}

		// Changes with every value of a row, the player's included.
		unsigned long long	Hash	() const
		{
			unsigned long long h = m_on ? 1469598103934665603ull : 1099511628211ull;
			for (int i = 0; i < m_rows; ++i)
			{
				const SRow& row = m_row[i];
				if (row.flags & kText)
				{
					char text[kTextCap];
					Effective(row, text);
					h = Mix(h, text);
					if (m_on)	h = Mix(h, row.text);
				}
				else
				{
					h = Mix(h, Word(row));
					if (m_on)	h = Mix(h, row.user);
				}
			}
			return h;
		}
		static unsigned long long	Mix	(unsigned long long h, unsigned word)	{ return (h ^ word) * 1099511628211ull; }
		static unsigned long long	Mix	(unsigned long long h, const char* text)
		{
			for (; *text; ++text)	h = Mix(h, unsigned((unsigned char)*text));
			return Mix(h, 256u);
		}

		// A '*' at the end of the name makes it a prefix. FALSE: the list is full.
		bool		AddRefused	(const char* name, int (*unless)())
		{
			if (m_refused == kRefused)	return false;
			m_ref[m_refused].name	= name;
			m_ref[m_refused].unless	= unless;
			++m_refused;
			return true;
		}
		// 'writes': the command has a value or a line in the configuration. A full name goes before a prefix.
		bool		Refuses		(const char* name, bool writes) const
		{
			if (writes)	return false;
			const SRefused* found = 0;
			for (int i = 0; i < m_refused; ++i)
			{
				const SRefused& r	= m_ref[i];
				const size_t len	= strlen(r.name);
				if (len && r.name[len - 1] == '*')
				{
					if (!found && !strncmp(r.name, name, len - 1))	found = &r;
				}
				else if (!strcmp(r.name, name))
				{
					found = &r;
					break;
				}
			}
			return found && !(found->unless && found->unless());
		}

	private:
		struct SRefused { const char* name; int (*unless)(); };

		static unsigned	Word	(const SRow& row)					{ unsigned w; memcpy(&w, row.var, 4); return w; }
		static void		SetWord	(const SRow& row, unsigned w)		{ memcpy(row.var, &w, 4); }
		static bool		Differs	(const SRow& row, const char* text)
		{
			const float number = (float)atof(text);
			unsigned bits;
			memcpy(&bits, &number, 4);
			return bits != row.pure_word;
		}
		void		Effective	(const SRow& row, char (&text)[kTextCap]) const
		{
			text[0] = 0;
			if (m_read)	m_read(row.name, text, kTextCap);
		}

		void		Keep		(SRow& row)
		{
			row.told = false;
			if (row.flags & kText)
			{
				Effective(row, row.text);
				row.moved = Differs(row, row.text);
				if (row.moved)	row.apply_text(0);
				return;
			}
			row.user	= Word(row);
			row.moved	= row.user != row.pure_word;
			SetWord(row, row.pure_word);
		}
		void		GiveBack	(SRow& row)
		{
			if (row.flags & kText)
			{
				row.moved = Differs(row, row.text);
				if (row.moved)	row.apply_text(row.text);
				return;
			}
			row.moved	= row.user != row.pure_word;
			SetWord(row, row.user);
		}
		void		Tell		()
		{
			for (int i = 0; i < m_rows; ++i)
				if (m_row[i].moved && m_row[i].changed)	m_row[i].changed();
		}

		ReadText	m_read;
		SRow		m_row[kRows];
		SRefused	m_ref[kRefused];
		int			m_rows, m_refused;
		bool		m_on;
	};

	// Command texts of other threads, first in, first out.
	class CTextQueue
	{
	public:
		enum { kTexts = 16, kLength = 1024 };

		CTextQueue() : m_first(0), m_count(0) {}

		// FALSE: no room, or the text is too long; it is never cut.
		bool		Push		(const char* name, const char* args)
		{
			const size_t n = strlen(name), a = strlen(args);
			if (m_count == kTexts || n + 1 + a + 1 > kLength)	return false;
			char* text = m_text[(m_first + m_count) % kTexts];
			memcpy(text, name, n);
			if (a)
			{
				text[n] = ' ';
				memcpy(text + n + 1, args, a);
				text[n + 1 + a] = 0;
			}
			else
				text[n] = 0;
			++m_count;
			return true;
		}
		bool		Pop			(char (&out)[kLength])
		{
			if (!m_count)	return false;
			memcpy(out, m_text[m_first], kLength);
			m_first = (m_first + 1) % kTexts;
			--m_count;
			return true;
		}
		bool		Empty		() const			{ return m_count == 0; }

	private:
		char		m_text[kTexts][kLength];
		int			m_first, m_count;
	};
}
