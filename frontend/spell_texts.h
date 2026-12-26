#pragma once

// Ours (EnhancedItemInfo): what each spell does, in finished text for the item display. eqgame has none.
// spell_texts.cpp is generated from the server's database and formulas: tools/generate-spell-texts.py says
// how. Nothing is worked out here, so the text is the same for everyone, and a server with other data than
// that database can do something else than is said.

namespace SpellTexts
{
	// Each field is whole lines ending in <BR> (but `classes`, one without), or "".
	struct Spell
	{
		int id;
		const char *cast;    // "Cast Time: 2s"
		const char *recast;  // "Recast Time: 2.2s"
		const char *reach;   // Target, Duration, Resist, Range, Only Outdoors
		const char *classes; // "Class: SHM (1) ENC (1) BST (15)"
		const char *effects; // "  1: Increase Strength by 5 (L1) to 10 (L6)"
	};
	const Spell *Find(int id); // null for one the server doesn't have
}
