// The Croft's cottage, mended (tools/croft_mend_art.py): each kind of upgrade bought puts one thing right on it: the big hole
// in the thatch (Storage), the small one (Harvest), the torn eaves (Hunting grounds), a flower box (Farm beds), a chimney that smokes
// (Stations), the boarded wall (Paddock), a lantern (Livestock), whole windows with light in them (Training dummy).
// It is the map's own ground layer: spare tiles of its set take the mended cells, no sprite and no memory is held.
#pragma once
#include <nds.h>

void CroftMend_OnMapLoad(void);             // Level_Load, before the hour's grade: the mended cells into the map
void CroftMend_Update(void);                // the smoke; an upgrade bought just now
