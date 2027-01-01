#include "stdafx.h"
#include "UICellItemFactory.h"
#include "UICellCustomItems.h"
#include "../TasFrozenWindows.h"
#include "../../TASReplayer.h"		// g_tas_replayer_ui_isolation



static CUICellItem* create_cell_item_body(CInventoryItem* itm)
{

	CWeaponAmmo* pAmmo					= smart_cast<CWeaponAmmo*>(itm);
	if(pAmmo)							return xr_new<CUIAmmoCellItem>(pAmmo);

	CWeapon* pWeapon					= smart_cast<CWeapon*>(itm);
	if(pWeapon)							return xr_new<CUIWeaponCellItem>(pWeapon);

	return xr_new<CUIInventoryCellItem>(itm);
}

CUICellItem*	create_cell_item(CInventoryItem* itm)
{
	CUICellItem* cell					= create_cell_item_body(itm);
	// The TAS editor's frozen world (tas_editor_predict_loot), and a running program with tas_replayer_ui_isolation 1 (plan
	// 2026-12-03-tas-loot-live-vs-true D3): a cell made there has no last press (its constructor leaves the time unset), so
	// the tick-clock double click cannot pair with a leftover value. TasFrozenCellMade checks the full predicate.
	if (g_tas_world_frozen || g_tas_replayer_ui_isolation)	TasFrozenCellMade(cell);
	return								cell;
}
