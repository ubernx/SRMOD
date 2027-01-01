#pragma once

// srm_pure 0/1: at 1 everything that is not allowed in a normal run has no effect, and the player keeps his settings.
// Engine header: include it after the engine's stdafx.h. This unit names no tool; the code that owns a setting registers it.
//
// While pure, the engine variable behind a registered command holds its stock value and a table holds the player's. The
// console shows, takes and saves the player's value: for the length of such a call the command points at the word of the
// table (IConsole_Command::PureBind). The engine variable never holds the player's value while pure, so code that reads a
// setting by its variable or through CConsole::GetInteger and the like needs no test of its own.
// What is no variable asks SrmPureOn() at the place where it takes effect.

ENGINE_API BOOL SrmPureOn		();					// the state in effect; reads one int, any thread

enum
{
	SPR_HELPER = 1,									// does nothing alone: kept in the table, never named as "in effect"
	SPR_FLOAT  = 2,
	SPR_TEXT   = 4									// no variable: the text of Status() is kept
};

struct SSrmPureRow
{
	LPCSTR	name;									// the console command, a static string
	void*	var;									// the 4-byte word behind it; NULL with SPR_TEXT
	u32		pure_word;								// its value while pure (a float: its bits; with SPR_TEXT the bits of the number as a float)
	void	(*apply_text)(LPCSTR text_or_null);		// SPR_TEXT: NULL sets the stock value, else the player's text; else NULL
	u32		flags;
	void	(*changed)();							// after a switch changed the value in effect; may be NULL
};
// Main thread, when the command exists already. A second row of the same name replaces the first.
ENGINE_API void SrmPureAddRow		(const SSrmPureRow& row);
// An action that is refused while pure. A '*' at the end makes it a prefix. A command that writes a line into the
// configuration is never blocked, whatever the prefix says. 'unless' may be NULL; while it returns TRUE nothing is refused.
// An entry with the full name goes before a prefix.
ENGINE_API void SrmPureAddBlocked	(LPCSTR command, BOOL (*unless)());
// Something that is no variable. 'active' returns TRUE only while the thing has an effect now; 'detail' may get a short text.
// until_load: no setting ends it, also not srm_pure 1, only the next load does. Its name says that.
ENGINE_API void SrmPureAddFact		(LPCSTR name, BOOL (*active)(char* detail, u32 cap), BOOL until_load = FALSE);
// refuse: a reason not to switch to 1 now, or NULL. before: ends what runs, in front of the switch to 1. after: behind a
// switch either way. Each may be NULL.
ENGINE_API void SrmPureAddSwitch	(LPCSTR (*refuse)(), void (*before)(), void (*after)(BOOL on));

// TRUE while a command is bound to the word of the table: an Execute that does more than set its variable stops there.
ENGINE_API BOOL SrmPureInUserScope	();

struct SSrmPureItem
{
	LPCSTR	name;
	char	effective[64], user[64];				// a fact: its detail, and empty
	u32		flags;
	BOOL	fact, active;							// active: not allowed in a normal run, and in effect now
};
ENGINE_API u32	SrmPureItems		(SSrmPureItem* out, u32 cap);	// every row and fact; main thread
// How many are active, and the first names; until_load gets how many of all these only a load ends. Cheap; main thread.
ENGINE_API u32	SrmPureActive		(LPCSTR* names, u32 cap, u32* until_load = NULL);
ENGINE_API u32	SrmPureSerial		();								// rises with every switch and every change that SrmPureItems would show

// Between XR_IOConsole.cpp, xr_ioc_cmd.cpp and SrmPure.cpp.
class ENGINE_API IConsole_Command;
class IWriter;
void			SrmPureRegister		();									// the command itself
// The console has looked the command up. TRUE: another thread asked, the main thread runs it in its next frame. Only what
// belongs to srm_pure waits: at 0 the command itself, at 1 also the rows, the refused actions and cfg_save.
BOOL			SrmPureQueue		(IConsole_Command& command, LPCSTR args);
// TRUE: it is done, or refused, and the console does nothing more. 'args' may be empty.
BOOL			SrmPureExecute		(IConsole_Command& command, LPCSTR args);
void			SrmPureSave			(IConsole_Command& command, IWriter* F);	// instead of command.Save
void			SrmPureStatus		(IConsole_Command& command, char (&status)[256]);	// what the player set
void			SrmPureFrame		();									// once per frame: what other threads asked for
void			SrmPureLook			();									// once per frame, in front of whoever asks for the serial: raises it
